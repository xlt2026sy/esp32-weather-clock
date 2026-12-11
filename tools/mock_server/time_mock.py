#!/usr/bin/env python3
"""阿里云时间接口（契约 A）的本地 mock。仅使用 Python 标准库。

独立运行::

    python tools/mock_server/time_mock.py --port 8080

被测试复用::

    from time_mock import create_server
    server = create_server(port=0)   # 随机端口，便于单测

契约权威文档：docs/api-contract.md（字段/错误码以该文档为准，本文件必须与之一致）。
"""

from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import os
import re
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any, Dict, Optional, Tuple
from urllib.parse import urlparse

TIME_PATH = "/api/v1/time"
HEALTH_PATH = "/api/v1/health"

DEFAULT_TZ = "Asia/Shanghai"
DEFAULT_SOURCE = "aliyun-ecs"
DEFAULT_DEVICE_KEY = "dev-secret"
DEVICE_KEY_ENV = "MOCK_DEVICE_KEY"

DEVICE_ID_RE = re.compile(r"^[0-9a-f]{16}$")
DEVICE_TS_RE = re.compile(r"^[0-9]{1,20}$")


def device_key() -> str:
    """签名密钥：环境变量 MOCK_DEVICE_KEY，缺省 dev-secret。"""
    return os.environ.get(DEVICE_KEY_ENV) or DEFAULT_DEVICE_KEY


def now_ms(skew_seconds: int = 0) -> int:
    return int(time.time() * 1000) + int(skew_seconds) * 1000


def sign(key: str, unix_ms: int) -> str:
    """sig = HMAC-SHA256(key, str(unix_ms)) 的小写 hex。"""
    return hmac.new(
        key.encode("utf-8"),
        str(unix_ms).encode("ascii"),
        hashlib.sha256,
    ).hexdigest()


def build_time_payload(skew_seconds: int = 0, key: Optional[str] = None) -> Dict[str, Any]:
    unix_ms = now_ms(skew_seconds)
    return {
        "unix_ms": unix_ms,
        "tz": DEFAULT_TZ,
        "source": DEFAULT_SOURCE,
        "sig": sign(key or device_key(), unix_ms),
    }


def error_payload(code: str) -> Dict[str, str]:
    return {"error": code}


def build_health_payload(skew_seconds: int = 0) -> Dict[str, Any]:
    return {
        "status": "ok",
        "service": "aliyun-time-mock",
        "skew_seconds": int(skew_seconds),
    }


class TimeMockHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "AliyunTimeMock/1.0"

    def log_message(self, fmt: str, *args: Any) -> None:
        if getattr(self.server, "quiet", True):
            return
        BaseHTTPRequestHandler.log_message(self, fmt, *args)

    def _send_json(self, status: int, payload: Dict[str, Any], extra: Optional[Dict[str, str]] = None) -> None:
        body = json.dumps(payload, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        for name, value in (extra or {}).items():
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)
        self.close_connection = True

    def do_GET(self) -> None:  # noqa: N802
        path = urlparse(self.path).path.rstrip("/") or "/"
        if path == TIME_PATH:
            self._handle_time()
        elif path == HEALTH_PATH:
            self._send_json(200, build_health_payload(getattr(self.server, "skew_seconds", 0)))
        elif path == "/":
            self._send_json(200, {"service": "aliyun-time-mock", "endpoints": [TIME_PATH, HEALTH_PATH]})
        else:
            self._send_json(404, error_payload("not_found"))

    def _method_not_allowed(self) -> None:
        self._send_json(405, error_payload("method_not_allowed"), extra={"Allow": "GET"})

    do_POST = _method_not_allowed
    do_PUT = _method_not_allowed
    do_PATCH = _method_not_allowed
    do_DELETE = _method_not_allowed

    def _handle_time(self) -> None:
        device_id = (self.headers.get("X-Device-Id") or "").strip()
        device_ts = (self.headers.get("X-Device-Ts") or "").strip()

        if not device_id:
            self._send_json(400, error_payload("missing_device_id"))
            return
        if not DEVICE_ID_RE.match(device_id):
            self._send_json(400, error_payload("invalid_device_id"))
            return
        if not device_ts:
            self._send_json(400, error_payload("missing_device_ts"))
            return
        if not DEVICE_TS_RE.match(device_ts):
            self._send_json(400, error_payload("invalid_device_ts"))
            return

        self._send_json(
            200,
            build_time_payload(
                getattr(self.server, "skew_seconds", 0),
                getattr(self.server, "signing_key", None),
            ),
        )


class ThreadingTimeMockServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(
        self,
        address: Tuple[str, int],
        handler: Any = TimeMockHandler,
        *,
        skew_seconds: int = 0,
        signing_key: Optional[str] = None,
        quiet: bool = True,
    ) -> None:
        super().__init__(address, handler)
        self.skew_seconds = int(skew_seconds)
        self.signing_key = signing_key
        self.quiet = quiet


def create_server(
    host: str = "127.0.0.1",
    port: int = 0,
    *,
    skew: int = 0,
    signing_key: Optional[str] = None,
    quiet: bool = True,
) -> ThreadingTimeMockServer:
    """创建一个未启动 serve_forever 的 mock server（port=0 时由内核分配端口）。"""
    return ThreadingTimeMockServer(
        (host, port),
        TimeMockHandler,
        skew_seconds=skew,
        signing_key=signing_key,
        quiet=quiet,
    )


def main(argv: Optional[list] = None) -> int:
    parser = argparse.ArgumentParser(description="阿里云时间接口本地 mock（契约 A）")
    parser.add_argument("--host", default="127.0.0.1", help="监听地址，默认 127.0.0.1")
    parser.add_argument("--port", type=int, default=8080, help="监听端口，默认 8080；0 表示随机端口")
    parser.add_argument("--skew", type=int, default=0, help="时间偏移秒数（可为负），用于模拟设备侧时间偏差")
    args = parser.parse_args(argv)

    server = create_server(args.host, args.port, skew=args.skew, quiet=False)
    host, port = server.server_address[0], server.server_address[1]
    print("aliyun time mock: http://%s:%d%s  (skew=%ds)" % (host, port, TIME_PATH, args.skew))
    print("health          : http://%s:%d%s" % (host, port, HEALTH_PATH))
    print("device key env  : %s (default %s)" % (DEVICE_KEY_ENV, DEFAULT_DEVICE_KEY))
    try:
        server.serve_forever(poll_interval=0.2)
    except KeyboardInterrupt:
        print("\nstopping")
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
