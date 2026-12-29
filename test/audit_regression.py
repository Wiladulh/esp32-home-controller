#!/usr/bin/env python3
"""Regression checks for the full-firmware audit fixes (source-level, no hardware needed).

Each check pins one fix so a later change cannot silently bring the bug back.
"""
from pathlib import Path
import sys

ROOT = Path(__file__).resolve().parents[1]

def read(rel):
    return (ROOT / rel).read_text(encoding="utf-8")

main = read("src/main.cpp")
web = read("src/web.cpp")
config = read("src/config.cpp")
config_h = read("src/config.h")
fan = read("src/fan.cpp")
temperature = read("src/temperature_fan.cpp")
sensor = read("src/sensor.cpp")
itag = read("src/itag.cpp")
oled = read("src/oled_clock.cpp")
mqtt = read("src/mqtt.cpp")
led = read("src/led_clock.cpp")
readme = read("README.md")
index = read("data/index.html")

checks = [
    # WiFi / network
    ("station keeps retrying while setup AP is up", "WIFI_AP_STA" in main and "stopAp()" in main),
    ("setup AP no longer disables the station", "WiFi.disconnect(true)" not in main),
    ("MQTT waits for NTP only for TLS schemes", "mqttNeedsClock()" in main and 'strcmp(scheme, "wss") == 0' in main),
    ("safe mode drives outputs OFF on allowed pins", "forceSafeOutputsOff(bootConfig)" in main and "GpioMap::isAllowed(gpio)" in main),
    # Config
    ("unreadable config blocks saves", "configLoadFailed" in config and "save refused" in config),
    ("factory reset clears the load-failure flag", "configLoadFailed = false;" in config),
    ("save verifies and rolls back NVS", "Put the running configuration back" in config),
    ("save uses no heap copy of the configuration", "static char buffer[MAX_CONFIG_NVS_STRING_SIZE + 1];" in config),
    ("restart only for begin()-time settings", "bool needsRestart(const AppConfig& before" in config_h and "restartNeeded" in web),
    ("LED thermal sensor type validated as stored", "doc[\"ledThermalSensor\"][\"type\"] | (uint8_t)out.ledThermalSensor.type" in config),
    # Web
    ("body slot release uses ownership ticket", "bodyPool[i].ticket == ticket" in web),
    ("session token compared under mutex, constant time", "difference |= static_cast<uint8_t>(supplied[i] ^ session.token[i]);" in web),
    ("config response generation supersedes stalled streams", "configResponseGeneration" in web and "if (!owner) return 0;" in web),
    ("fan/auto requires a JSON body", "server.on(\"/api/fan/auto\", HTTP_POST" in web and
        "RequestBodyGuard bodyGuard(takeRequestBody(req));\n    if (!bodyUsable(req, bodyGuard.body)) return;\n    const AppConfig cfg = Config::get();\n    if (!cfg.fan.enabled" in web),
    # Fan / sensor
    ("manual fan override expires", "MANUAL_OVERRIDE_MS = 60UL * 60UL * 1000UL" in fan),
    ("stale room sensor drives fan to speed 1", "const uint8_t selected = fresh" in temperature and "kStaleFanSpeed = 1" in temperature),
    ("pending DS18B20 conversion keeps last good reading", "only a failed read marks" in sensor.lower() or "Only a failed read marks" in sensor),
    # Auth and OTA session (review fixes)
    ("alarm stop requires the PIN session", 'server.on("/api/alarm/stop", HTTP_POST, [](AsyncWebServerRequest* req) {\n    REQUIRE_AUTH(req);' in web),
    ("OTA chunks re-check the session", "if (!sessionValid(req)) {\n    Ota::abortUpload();" in web and web.index("if (!sessionValid(req)) {\n    Ota::abortUpload();") < web.index("Ota::writeChunk(index, data, len)")),
    ("OTA finished response no longer depends on expiry", "if (req->_tempObject == &otaFinishedTag) {\n      sendJson(req, 200" in web and web.index("if (req->_tempObject == &otaAcceptedTag) Ota::abortUpload();") < web.index("REQUIRE_AUTH(req);\n    sendError(req, 400, \"firmware upload failed")),
    ("alarm stop button asks for the PIN when logged out", 'if (!token) return showLogin("Enter the PIN to stop the alarm.");' in index),
    # iTag / BLE
    ("scan results are capped", "FOUND_MAX = 32" in itag and "found.size() < FOUND_MAX" in itag),
    ("connect attempt has a guard timeout", "CONNECT_GUARD_MS = 20000" in itag and "cancelConnect()" in itag),
    ("BLE stack released when iTag is disabled", "NimBLEDevice::deinit(true)" in itag),
    # MQTT / LED / OLED
    ("MQTT error event schedules a retry", "case MQTT_EVENT_ERROR:" in mqtt and "scheduleReconnect();\n      }" in mqtt),
    ("LED automatic colour interval never zero", "intervalSec = activeCfg.autoColorIntervalSec > 0" in led),
    ("OLED probes the bus and stops after repeated failures", "OLED_MAX_FAILURES" in oled and "Wire.endTransmission() != 0" in oled),
    # Heap pressure with TLS MQTT (WebUI stalls when the largest free block is small)
    ("status JSON is serialized into a fixed buffer", "char statusJsonBuffer[STATUS_JSON_CAPACITY];" in web and "serializeJson(d, output, capacity)" in web),
    ("status reports the largest free block", "d[\"heapLargest\"]" in web),
    ("MQTT buffers and task stack are explicit", "mc.buffer.out_size = 512;" in mqtt and "mc.task.stack_size = 6144;" in mqtt),
    ("MQTT logs heap before start and after connect", "[mqtt] heap before start" in mqtt and "[mqtt] connected heap=" in mqtt),
    # Docs / WebUI
    ("README matches retained relay/fan publishes", "retained, dipublish firmware" in readme and "status tidak retained" not in readme),
    ("WebUI requests time out", "AbortController" in index and "setTimeout(() => controller.abort(), 8000)" in index),
    ("WebUI pauses status polling when hidden", "document.hidden" in index),
]

failed = [name for name, ok in checks if not ok]
for name, ok in checks:
    print(("PASS " if ok else "FAIL ") + name)
if failed:
    sys.exit(1)
