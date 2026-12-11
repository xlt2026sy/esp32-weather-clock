#!/usr/bin/env python3
"""心知天气 v3（契约 B）的本地 mock。仅使用 Python 标准库。

按官方 v3 响应形状提供两个端点::

    GET /v3/weather/now.json?key=KEY&location=CITY&language=zh-Hans&unit=c
    GET /v3/life/suggestion.json?key=KEY&location=CITY&language=zh-Hans

独立运行::

    python tools/mock_server/weather_mock.py --port 8081

被测试复用::

    from weather_mock import create_server
    server = create_server(port=0)

契约权威文档：docs/api-contract.md。
"""

from __future__ import annotations

import argparse
import hashlib
import json
import re
from datetime import datetime, timedelta, timezone
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any, Dict, Optional, Tuple
from urllib.parse import parse_qs, urlparse

NOW_PATH = "/v3/weather/now.json"
LIFE_PATH = "/v3/life/suggestion.json"
HEALTH_PATH = "/health"

TZ_NAME = "Asia/Shanghai"
CST = timezone(timedelta(hours=8))
COUNTRY = "CN"
UNITS = ("c", "f")

# 官方 v3 免费版实况字段取值示例（形状为本项目契约的一部分）
NOW_TEXT = "晴"
NOW_CODE = "0"
NOW_TEMPERATURE = "23"

SUGGESTIONS = (
    {"type": "dressing", "brief": "较冷", "details": "建议着厚外套加毛衣等服装，体弱人群注意保暖。"},
    {"type": "sport", "brief": "较不宜", "details": "天气寒冷，推荐在室内进行休闲运动。"},
    {"type": "car_washing", "brief": "较适宜", "details": "未来一天无雨，风力较小，擦洗汽车至少能保持一天。"},
)


def location_id(city: str) -> str:
    return hashlib.md5(city.encode("utf-8")).hexdigest()[:12].upper()


def build_location(city: str) -> Dict[str, str]:
    return {
        "id": location_id(city),
        "name": city,
        "country": COUNTRY,
        "timezone": TZ_NAME,
        "path": city,
    }


def last_update() -> str:
    return datetime.now(CST).replace(microsecond=0).isoformat()


def build_now_payload(city: str) -> Dict[str, Any]:
    return {
        "results": [
            {
                "location": build_location(city),
                "now": {"text": NOW_TEXT, "code": NOW_CODE, "temperature": NOW_TEMPERATURE},
                "last_update": last_update(),
            }
        ]
    }


def build_suggestion_payload(city: str) -> Dict[str, Any]:
    return {
        "results": [
            {
                "location": build_location(city),
                "suggestion": [dict(item) for item in SUGGESTIONS],
                "last_update": last_update(),
            }
        ]
    }


def error_payload(status_code: str, status_text: str) -> Dict[str, str]:
    return {"status": "failed", "status_code": status_code, "status_text": status_text}


def build_health_payload() -> Dict[str, Any]:
    return {"status": "ok", "service": "seniverse-weather-mock", "endpoints": [NOW_PATH, LIFE_PATH]}


class WeatherMockHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    server_version = "SeniverseWeatherMock/1.0"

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
        parsed = urlparse(self.path)
        path = parsed.path.rstrip("/") or "/"
        params = parse_qs(parsed.query, keep_blank_values=False)

        if path == HEALTH_PATH:
            self._send_json(200, build_health_payload())
            return
        if path not in (NOW_PATH, LIFE_PATH):
            self._send_json(404, error_payload("AP020001", "resource not found"))
            return

        key = (params.get("key") or [""])[0].strip()
        location = (params.get("location") or [""])[0].strip()
        if not key:
            self._send_json(400, error_payload("AP010001", "missing parameter: key"))
            return
        if not location:
            self._send_json(400, error_payload("AP010002", "missing parameter: location"))
            return

        if path == NOW_PATH:
            unit = (params.get("unit") or ["c"])[0].strip().lower()
            if unit not in UNITS:
                self._send_json(400, error_payload("AP010003", "invalid parameter: unit"))
                return
            self._send_json(200, build_now_payload(location))
            return

        self._send_json(200, build_suggestion_payload(location))

    def _method_not_allowed(self) -> None:
        self._send_json(405, error_payload("AP020002", "method not allowed"), extra={"Allow": "GET"})

    do_POST = _method_not_allowed
    do_PUT = _method_not_allowed
    do_PATCH = _method_not_allowed
    do_DELETE = _method_not_allowed


class ThreadingWeatherMockServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True

    def __init__(self, address: Tuple[str, int], handler: Any = WeatherMockHandler, *, quiet: bool = True) -> None:
        super().__init__(address, handler)
        self.quiet = quiet


def create_server(host: str = "127.0.0.1", port: int = 0, *, quiet: bool = True) -> ThreadingWeatherMockServer:
    """创建一个未启动 serve_forever 的 mock server（port=0 时由内核分配端口）。"""
    return ThreadingWeatherMockServer((host, port), WeatherMockHandler, quiet=quiet)


def main(argv: Optional[list] = None) -> int:
    parser = argparse.ArgumentParser(description="心知天气 v3 本地 mock（契约 B）")
    parser.add_argument("--host", default="127.0.0.1", help="监听地址，默认 127.0.0.1")
    parser.add_argument("--port", type=int, default=8081, help="监听端口，默认 8081；0 表示随机端口")
    args = parser.parse_args(argv)

    server = create_server(args.host, args.port, quiet=False)
    host, port = server.server_address[0], server.server_address[1]
    print("seniverse weather mock: http://%s:%d%s" % (host, port, NOW_PATH))
    print("                       http://%s:%d%s" % (host, port, LIFE_PATH))
    try:
        server.serve_forever(poll_interval=0.2)
    except KeyboardInterrupt:
        print("\nstopping")
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
