#!/usr/bin/env python3
"""契约 A / B 的回归单测。零第三方依赖（仅标准库 unittest / urllib）。

    python tools/mock_server/contract_test.py

不占固定端口（127.0.0.1:0）、不联网：两个 mock 在进程内起临时端口，
测试结束后 shutdown 并回收线程。文档 docs/api-contract.md 的 JSON 示例
也被当作文档断言的一部分校验，避免"文档一套、代码一套"。
"""

from __future__ import annotations

import hashlib
import hmac
import json
import os
import re
import sys
import threading
import time
import unittest
import urllib.error
import urllib.parse
import urllib.request
from datetime import datetime, timedelta

HERE = os.path.dirname(os.path.abspath(__file__))
REPO_ROOT = os.path.dirname(os.path.dirname(HERE))
CONTRACT_DOC = os.path.join(REPO_ROOT, "docs", "api-contract.md")
if HERE not in sys.path:
    sys.path.insert(0, HERE)

import time_mock  # noqa: E402
import weather_mock  # noqa: E402

# 单测强制使用默认密钥，避免外部 MOCK_DEVICE_KEY 影响断言
os.environ.pop(time_mock.DEVICE_KEY_ENV, None)
SECRET = time_mock.device_key()

DEVICE_ID = "0123456789abcdef"
REQUEST_TIMEOUT = 5.0
CITY = "北京"

NOW_PATH = weather_mock.NOW_PATH
LIFE_PATH = weather_mock.LIFE_PATH


def http_json(port: int, path: str, headers=None, method: str = "GET"):
    """发一个请求，返回 (status, json body)；4xx/5xx 也解析 body 而不是抛异常。"""
    url = "http://127.0.0.1:%d%s" % (port, path)
    data = b"" if method != "GET" else None
    request = urllib.request.Request(url, data=data, headers=headers or {}, method=method)
    try:
        with urllib.request.urlopen(request, timeout=REQUEST_TIMEOUT) as response:
            return response.status, json.loads(response.read().decode("utf-8"))
    except urllib.error.HTTPError as exc:
        return exc.code, json.loads(exc.read().decode("utf-8"))


class Served:
    """把一个未启动的 mock server 放到后台线程里跑。"""

    def __init__(self, server) -> None:
        self.server = server
        self.port = server.server_address[1]
        self._thread = threading.Thread(
            target=server.serve_forever,
            kwargs={"poll_interval": 0.02},
            name="mock-%d" % self.port,
            daemon=True,
        )
        self._thread.start()

    def get(self, path: str, headers=None, method: str = "GET"):
        return http_json(self.port, path, headers=headers, method=method)

    def close(self) -> None:
        self.server.shutdown()
        self.server.server_close()
        self._thread.join(timeout=5)


def shape(value):
    """结构与类型骨架，用于文档示例与实际响应逐字段比对。"""
    if isinstance(value, dict):
        return {key: shape(value[key]) for key in sorted(value)}
    if isinstance(value, list):
        return [shape(value[0])] if value else []
    return type(value).__name__


def doc_json_blocks():
    if not os.path.isfile(CONTRACT_DOC):
        return None
    with open(CONTRACT_DOC, encoding="utf-8") as handle:
        text = handle.read()
    return re.findall(r"```json[^\n]*\n(.*?)```", text, re.S)


def doc_json_block(anchor: str):
    blocks = doc_json_blocks()
    if blocks is None:
        return None
    candidates = [json.loads(raw) for raw in blocks if anchor in raw]
    if not candidates:
        raise AssertionError("docs/api-contract.md 缺少包含 %r 的 json 示例块" % anchor)
    return candidates[0]


TIME_SERVER = None
WEATHER_SERVER = None


def setUpModule() -> None:
    global TIME_SERVER, WEATHER_SERVER
    TIME_SERVER = Served(time_mock.create_server(port=0))
    WEATHER_SERVER = Served(weather_mock.create_server(port=0))


def tearDownModule() -> None:
    for served in (TIME_SERVER, WEATHER_SERVER):
        if served is not None:
            served.close()


class TimeContractTest(unittest.TestCase):
    """契约 A：GET /api/v1/time"""

    def request_time(self, device_id=DEVICE_ID, device_ts="1750000000"):
        headers = {}
        if device_id is not None:
            headers["X-Device-Id"] = device_id
        if device_ts is not None:
            headers["X-Device-Ts"] = device_ts
        return TIME_SERVER.get(time_mock.TIME_PATH, headers=headers)

    def test_01_success_has_exactly_the_four_contract_fields(self):
        status, body = self.request_time()
        self.assertEqual(status, 200)
        self.assertEqual(sorted(body), ["sig", "source", "tz", "unix_ms"])
        self.assertIsInstance(body["unix_ms"], int)
        self.assertGreater(body["unix_ms"], 1_600_000_000_000)
        self.assertIsInstance(body["tz"], str)
        self.assertEqual(body["tz"], "Asia/Shanghai")
        self.assertIsInstance(body["source"], str)
        self.assertEqual(body["source"], "aliyun-ecs")
        self.assertIsInstance(body["sig"], str)

    def test_02_sig_recomputes_independently(self):
        status, body = self.request_time()
        self.assertEqual(status, 200)
        expected = hmac.new(
            SECRET.encode("utf-8"),
            str(body["unix_ms"]).encode("ascii"),
            hashlib.sha256,
        ).hexdigest()
        self.assertEqual(body["sig"], expected)
        self.assertRegex(body["sig"], r"^[0-9a-f]{64}$")

    def test_03_unix_ms_tracks_wall_clock(self):
        status, body = self.request_time()
        self.assertEqual(status, 200)
        drift_ms = abs(body["unix_ms"] - int(time.time() * 1000))
        self.assertLess(drift_ms, 5000, "unix_ms 与本地时钟偏差过大: %d ms" % drift_ms)

    def test_04_missing_device_id_is_400(self):
        status, body = self.request_time(device_id=None)
        self.assertEqual(status, 400)
        self.assertEqual(body, {"error": "missing_device_id"})

    def test_05_invalid_device_id_is_400(self):
        for bad in ("0123456789ABCDEF", "0123", "zzzzzzzzzzzzzzzz", "0123456789abcde"):
            with self.subTest(device_id=bad):
                status, body = self.request_time(device_id=bad)
                self.assertEqual(status, 400)
                self.assertEqual(body, {"error": "invalid_device_id"})

    def test_06_missing_device_ts_is_400(self):
        status, body = self.request_time(device_ts=None)
        self.assertEqual(status, 400)
        self.assertEqual(body, {"error": "missing_device_ts"})

    def test_07_invalid_device_ts_is_400(self):
        for bad in ("abc", "-1", "12.5"):
            with self.subTest(device_ts=bad):
                status, body = self.request_time(device_ts=bad)
                self.assertEqual(status, 400)
                self.assertEqual(body, {"error": "invalid_device_ts"})

    def test_08_unknown_path_is_404_with_error_code(self):
        status, body = TIME_SERVER.get("/api/v1/does-not-exist")
        self.assertEqual(status, 404)
        self.assertEqual(body, {"error": "not_found"})

    def test_09_wrong_method_is_405_with_error_code(self):
        status, body = TIME_SERVER.get(time_mock.TIME_PATH, method="POST")
        self.assertEqual(status, 405)
        self.assertEqual(body, {"error": "method_not_allowed"})

    def test_10_skew_shifts_unix_ms_and_signature_follows(self):
        served = Served(time_mock.create_server(port=0, skew=120))
        try:
            status, body = http_json(
                served.port,
                time_mock.TIME_PATH,
                headers={"X-Device-Id": DEVICE_ID, "X-Device-Ts": "1750000000"},
            )
        finally:
            served.close()
        self.assertEqual(status, 200)
        expected_ms = int(time.time() * 1000) + 120 * 1000
        self.assertLess(abs(body["unix_ms"] - expected_ms), 5000)
        self.assertEqual(
            body["sig"],
            hmac.new(SECRET.encode("utf-8"), str(body["unix_ms"]).encode("ascii"), hashlib.sha256).hexdigest(),
        )

    def test_11_health_endpoint(self):
        status, body = TIME_SERVER.get(time_mock.HEALTH_PATH)
        self.assertEqual(status, 200)
        self.assertEqual(sorted(body), ["service", "skew_seconds", "status"])
        self.assertEqual(body["status"], "ok")
        self.assertEqual(body["service"], "aliyun-time-mock")
        self.assertEqual(body["skew_seconds"], 0)

    def test_12_doc_example_matches_live_response(self):
        example = doc_json_block('"unix_ms"')
        if example is None:
            self.skipTest("docs/api-contract.md not found; doc-vs-mock check skipped")
        status, body = self.request_time()
        self.assertEqual(status, 200)
        self.assertEqual(shape(example), shape(body), "文档示例字段/类型与 mock 返回不一致")
        self.assertEqual(
            example["sig"],
            hmac.new(SECRET.encode("utf-8"), str(example["unix_ms"]).encode("ascii"), hashlib.sha256).hexdigest(),
            "文档示例里的 sig 与其 unix_ms 不自洽",
        )


class WeatherContractTest(unittest.TestCase):
    """契约 B：心知天气 v3（weather/now 与 life/suggestion）"""

    def query(self, path, params):
        return WEATHER_SERVER.get(path + "?" + urllib.parse.urlencode(params))

    def now_params(self, **overrides):
        params = {"key": "TESTKEY", "location": CITY, "language": "zh-Hans", "unit": "c"}
        params.update(overrides)
        return params

    def life_params(self, **overrides):
        params = {"key": "TESTKEY", "location": CITY, "language": "zh-Hans"}
        params.update(overrides)
        return params

    def test_01_now_shape(self):
        status, body = self.query(NOW_PATH, self.now_params())
        self.assertEqual(status, 200)
        self.assertEqual(sorted(body), ["results"])
        self.assertEqual(len(body["results"]), 1)
        result = body["results"][0]
        self.assertEqual(sorted(result), ["last_update", "location", "now"])
        self.assertEqual(sorted(result["location"]), ["country", "id", "name", "path", "timezone"])
        self.assertEqual(sorted(result["now"]), ["code", "temperature", "text"])
        for field in ("id", "name", "country", "timezone", "path"):
            self.assertIsInstance(result["location"][field], str, "location.%s 必须是字符串" % field)
        for field in ("text", "code", "temperature"):
            self.assertIsInstance(result["now"][field], str, "now.%s 必须是字符串（含温度）" % field)
        self.assertEqual(result["location"]["country"], "CN")
        self.assertEqual(result["location"]["timezone"], "Asia/Shanghai")
        self.assertEqual(result["location"]["name"], CITY)
        self.assertEqual(result["now"]["code"], "0")

    def test_02_now_last_update_is_iso8601_with_offset(self):
        status, body = self.query(NOW_PATH, self.now_params())
        self.assertEqual(status, 200)
        raw = body["results"][0]["last_update"]
        self.assertIsInstance(raw, str)
        parsed = datetime.fromisoformat(raw)
        self.assertIsNotNone(parsed.tzinfo, "last_update 必须带时区偏移")
        self.assertEqual(parsed.utcoffset(), timedelta(hours=8))

    def test_03_suggestion_shape(self):
        status, body = self.query(LIFE_PATH, self.life_params())
        self.assertEqual(status, 200)
        self.assertEqual(sorted(body), ["results"])
        result = body["results"][0]
        self.assertEqual(sorted(result), ["last_update", "location", "suggestion"])
        self.assertEqual(sorted(result["location"]), ["country", "id", "name", "path", "timezone"])
        self.assertIsInstance(result["suggestion"], list)
        self.assertEqual(len(result["suggestion"]), 3)
        self.assertEqual(
            sorted(item["type"] for item in result["suggestion"]),
            ["car_washing", "dressing", "sport"],
        )
        for item in result["suggestion"]:
            self.assertEqual(sorted(item), ["brief", "details", "type"])
            self.assertIsInstance(item["brief"], str)
            self.assertIsInstance(item["details"], str)
            self.assertTrue(item["brief"])
            self.assertTrue(item["details"])

    def test_04_suggestion_last_update_is_iso8601(self):
        status, body = self.query(LIFE_PATH, self.life_params())
        self.assertEqual(status, 200)
        parsed = datetime.fromisoformat(body["results"][0]["last_update"])
        self.assertEqual(parsed.utcoffset(), timedelta(hours=8))

    def test_05_missing_key_is_documented_error_shape(self):
        params = self.now_params()
        params.pop("key")
        status, body = self.query(NOW_PATH, params)
        self.assertEqual(status, 400)
        self.assertEqual(sorted(body), ["status", "status_code", "status_text"])
        self.assertEqual(body["status"], "failed")
        self.assertEqual(body["status_code"], "AP010001")

    def test_06_missing_location_is_documented_error_shape(self):
        params = self.life_params()
        params.pop("location")
        status, body = self.query(LIFE_PATH, params)
        self.assertEqual(status, 400)
        self.assertEqual(sorted(body), ["status", "status_code", "status_text"])
        self.assertEqual(body["status_code"], "AP010002")

    def test_07_invalid_unit_is_documented_error_shape(self):
        status, body = self.query(NOW_PATH, self.now_params(unit="kelvin"))
        self.assertEqual(status, 400)
        self.assertEqual(body["status_code"], "AP010003")

    def test_08_unknown_path_is_404(self):
        status, body = WEATHER_SERVER.get("/v3/weather/forecast/3day.json")
        self.assertEqual(status, 404)
        self.assertEqual(body["status_code"], "AP020001")

    def test_09_doc_examples_match_live_response(self):
        now_example = doc_json_block('"now":')
        life_example = doc_json_block('"suggestion"')
        if now_example is None or life_example is None:
            self.skipTest("docs/api-contract.md not found; doc-vs-mock check skipped")

        status, now_body = self.query(NOW_PATH, self.now_params())
        self.assertEqual(status, 200)
        self.assertEqual(
            shape(now_example["results"][0]),
            shape(now_body["results"][0]),
            "文档中 now 示例与 mock 返回不一致",
        )

        status, life_body = self.query(LIFE_PATH, self.life_params())
        self.assertEqual(status, 200)
        self.assertEqual(
            shape(life_example["results"][0]),
            shape(life_body["results"][0]),
            "文档中 suggestion 示例与 mock 返回不一致",
        )


if __name__ == "__main__":
    unittest.main(verbosity=2)
