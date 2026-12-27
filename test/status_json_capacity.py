#!/usr/bin/env python3
"""Worst-case /api/status payload capacity and static-buffer regression test."""
import json
import re
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
web = (ROOT / "src/web.cpp").read_text(encoding="utf-8")
config = (ROOT / "src/config.h").read_text(encoding="utf-8")
status_start = web.index("bool buildStatusJson(")
status_end = web.index("// Config as shown in the Config tab", status_start)
status_code = web[status_start:status_end]

capacity_match = re.search(r"STATUS_JSON_CAPACITY\s*=\s*(\d+)", web)
relay_match = re.search(r"MAX_RELAYS\s*=\s*(\d+)", config)
name_match = re.search(r"NAME_LEN\s*=\s*(\d+)", config)
assert capacity_match and relay_match and name_match, "status/config capacity constants missing"
capacity = int(capacity_match.group(1))
relay_count = int(relay_match.group(1))
name_length = int(name_match.group(1)) - 1

def make_status(relay_name, fan_name):
    return {
        "heapInternal": 4294967295,
        "heapLargest": 4294967295,
        "mqtt": True,
        "mqttSubscriptionsReady": True,
        "mqttSubscriptionsExpected": 255,
        "mqttSubscriptionsAcked": 255,
        "mqttSubscriptionFailures": 4294967295,
        "itag": True,
        "itagEnabled": True,
        "ledClock": {
            "enabled": True,
            "mode": 2,
            "color": 16777215,
            "brightness": 100,
            "gradientSpeed": 10,
            "effectiveBrightness": 100,
            "thermalEnabled": True,
            "thermalSensorReady": True,
            "thermalTripped": True,
            "thermalSensorType": 255,
            "ledSensorReady": True,
            "ledSensorTemperatureC": 125.0,
            "temperatureC": 125.0,
        },
        "alarm": {"enabled": True, "ready": True, "active": True, "time": "23:59"},
        "relays": [
            {
                "index": index + 1,
                "name": relay_name,
                "on": True,
                "schedule": {"enabled": True, "on": "23:59", "off": "00:00"},
                "humanDetector": {"enabled": True, "holdSec": 65535, "detected": True},
            }
            for index in range(relay_count)
        ],
        "fan": {
            "name": fan_name,
            "speed": 255,
            "maxSpeed": 255,
            "temperatureAutoEnabled": True,
            "temperatureAutoActive": True,
            "temperatureAutoTarget": 255,
            "manualOverride": True,
        },
        "sensor": {
            "valid": True,
            "stale": False,
            "temp": 125.0,
            "hasHumidity": True,
            "humidity": 100.0,
        },
        "statusBuildUs": 4294967295,
    }

def encoded_size(value):
    return len(json.dumps(value, separators=(",", ":"), ensure_ascii=False).encode("utf-8"))

normal = make_status("R" * name_length, "F" * name_length)
escaped = make_status(chr(1) * name_length, chr(1) * name_length)
normal_size = encoded_size(normal)
escaped_size = encoded_size(escaped)
assert normal_size < capacity, f"normal worst-case payload {normal_size} exceeds {capacity}"
assert escaped_size < capacity, f"escaped-name payload {escaped_size} exceeds {capacity}"

required_source_guards = [
    ("status uses fixed 4096-byte buffer", "char statusJsonBuffer[STATUS_JSON_CAPACITY];" in web),
    ("status response is chunked", "req->beginChunkedResponse(" in status_code),
    ("status response does not create String(out)", "String(out)" not in status_code),
    ("status response no longer returns a String", "String statusJson()" not in status_code),
    ("status buffer is serialized directly", "serializeJson(d, output, capacity)" in status_code),
    ("overflow is logged", ' /api/status JSON output overflow' in status_code),
    ("document overflow is logged", ' /api/status JSON document overflow' in status_code),
    ("concurrent status request is bounded", '"status response busy"' in web),
    ("disconnect releases the buffer", "req->onDisconnect([generation]() { releaseStatusJsonBuffer(generation); });" in status_code),
    ("relay names avoid temporary String construction", 'String(cfg.relays[i].name)' not in web),
]
failed = [name for name, ok in required_source_guards if not ok]
for name, ok in required_source_guards:
    print(("PASS " if ok else "FAIL ") + name)
print(f"PASS worst-case status payload: {normal_size} bytes / {capacity} bytes")
print(f"PASS escaped relay/fan names: {escaped_size} bytes / {capacity} bytes")
if failed:
    raise SystemExit(1)
