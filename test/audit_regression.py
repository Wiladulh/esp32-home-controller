#!/usr/bin/env python3
"""Regression checks for the full-firmware audit fixes (source-level, no hardware needed).

Each check pins one fix so a later change cannot silently bring the bug back.
"""
from pathlib import Path
import re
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
ota = read("src/ota.cpp")
alarm = read("src/alarm.cpp")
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
    ("LED thermal cutoff validated after migration, NTC only",
        config.index("out.ledThermalSensor = out.sensor;") < config.index("requires a calibrated NTC") and
        "out.ledThermalSensor.type != SensorType::Ntc" in config),
    ("retired DS18B20 value is not a current sensor type", "Dht11 = 3, Ntc = 4" in config_h and "Ds18b20" not in config_h),
    ("stored config maps legacy DS18B20 to None", "sensorTypeFrom(" in config and "ConfigSource::Stored" in config),
    # Web
    ("body slot release uses ownership ticket", "bodyPool[i].ticket == ticket" in web),
    ("session token compared under mutex, constant time", "difference |= static_cast<uint8_t>(supplied[i] ^ session.token[i]);" in web),
    ("config response generation supersedes stalled streams", "configResponseGeneration" in web and "if (!owner) return 0;" in web),
    ("fan/auto requires a JSON body", "server.on(\"/api/fan/auto\", HTTP_POST" in web and
        "RequestBodyGuard bodyGuard(takeRequestBody(req));\n    if (!bodyUsable(req, bodyGuard.body)) return;\n    const AppConfig cfg = Config::get();\n    if (!cfg.fan.enabled" in web),
    # Fan / sensor
    ("manual fan override expires", "MANUAL_OVERRIDE_MS = 60UL * 60UL * 1000UL" in fan),
    ("stale room sensor drives fan to speed 1", "const uint8_t selected = fresh" in temperature and "kStaleFanSpeed = 1" in temperature),
    ("DS18B20/OneWire driver removed from sensor task", "OneWire" not in sensor and "DallasTemperature" not in sensor),
    ("LED thermal check accepts NTC only", "sensorType != SensorType::Ntc" in led and "Ds18b20" not in led),
    # WebUI / relay names / CI pin (review fixes)
    ("fan buttons use querySelectorAll helper", '$$("#fanBtns button")' in index and re.search(r'(?<!\$)\$\("#fanBtns button"\)', index) is None),
    ("api timeout covers the response body", "if (controller && controller.signal.aborted) throw e;" in index and index.index("res.json()") < index.index("if (timer) clearTimeout(timer);", index.index("res.json()"))),
    ("relay default names outlive JSON serialization", "char defaultRelayNames[MAX_RELAYS][10];" in web and "static_cast<const char*>(defaultRelayNames[i])" in web),
    ("platformio action pinned to a commit SHA", "platformio@01f463a4ced2e3acc3bce9e0b452e58bd9e65016" in read(".github/workflows/build.yml")),
    ("DS18B20 removed from PlatformIO libraries", "DallasTemperature" not in read("platformio.ini") and "OneWire" not in read("platformio.ini")),
    # Auth and OTA session (review fixes)
    ("alarm stop requires the PIN session", 'server.on("/api/alarm/stop", HTTP_POST, [](AsyncWebServerRequest* req) {\n    REQUIRE_AUTH(req);' in web),
    ("OTA chunks re-check the session", "if (!sessionValid(req)) {\n    otaRequestError = \"PIN session expired during firmware upload.\";\n    Ota::abortUpload();" in web and web.index("PIN session expired during firmware upload.") < web.index("Ota::writeChunk(index, data, len)")),
    ("OTA finished response no longer depends on expiry", "if (req->_tempObject == &otaFinishedTag) {\n      sendJson(req, 200" in web and web.index("if (req->_tempObject == &otaAcceptedTag) {\n      Ota::abortUpload();") < web.index("REQUIRE_AUTH(req);\n    sendError(req, 400, otaRequestError")),
    ("alarm stop button asks for the PIN when logged out", 'if (!token) return showLogin("Enter the PIN to stop the alarm.");' in index),
    # Firmware audit follow-ups (memory, OTA rollback, alarm, auth order, status stalls)
    ("OTA upload buffers are static, not heap-allocated per upload", "uint8_t fsBuffer[FS_WRITE_BUFFER_SIZE];" in ota and "uint8_t partitionTable[PARTITION_TABLE_SIZE];" in ota and "new (std::nothrow) uint8_t" not in ota and "allocateUploadBuffers" not in ota and "freeUploadBuffers" not in ota),
    ("OTA finish flushes the partial LittleFS buffer", "if (!flushFsBuffer()) uploadError" in ota),
    ("OTA rollback failure is reported to the caller", "bool rollbackRunningImage()" in ota and "if (!Ota::rollbackRunningImage())" in main),
    ("WiFi SSID match is not read every loop tick", "matchCheckedMs" in main and "nowMs - matchCheckedMs >= 1000UL" in main),
    ("alarm sounds even when the trigger day cannot be saved", "alarm sounds, but may repeat after a reboot" in alarm and "return;\n  }\n  lastTriggeredDay = today;" not in alarm),
    ("config POST checks auth before taking the body slot", "REQUIRE_AUTH(req);  // before the body slot is taken" in web and web.index("REQUIRE_AUTH(req);  // before the body slot") < web.index("RequestBodyGuard bodyGuard(takeRequestBody(req));", web.index("REQUIRE_AUTH(req);  // before the body slot"))),
    ("stalled status stream is superseded after a timeout", "STATUS_RESPONSE_TIMEOUT_MS" in web and "if (!statusStreamOwner(generation)) return 0;" in web),
    ("RTC/OLED pin conflict is logged at boot", "RTC pins differ from OLED pins" in main),
    ("stalled OTA upload is aborted in the loop without blocking", "UPLOAD_IDLE_TIMEOUT_MS = 30000" in ota and "xSemaphoreTake(uploadMutex, 0) != pdTRUE" in ota and "abortLocked();" in ota),
    ("OTA setup initialises the upload mutex and loop checks for stalls", "Ota::init();" in main and "Ota::expireStalledUpload(millis());" in main and "uploadMutex = xSemaphoreCreateMutex()" in ota),
    ("minimum LED brightness is 3 percent", "MIN_BRIGHTNESS_PERCENT = 3;" in read("src/led_clock.cpp") and "brightness must be 3 to 100" in read("src/led_clock.cpp")),
    ("stored config keeps thermal protection on without an NTC", "LED output stays off until one is set" in read("src/config.cpp") and "thermalProtectionEnabled = false;\n  }" not in read("src/config.cpp")[read("src/config.cpp").index("requires a calibrated NTC"):read("src/config.cpp").index("requires a calibrated NTC")+600]),
    ("shared sensor requires matching NTC calibration", "sameNtcCalibration" in read("src/sensor.cpp") and "(ledType != SensorType::Ntc || sameNtcCalibration)" in read("src/sensor.cpp")),
    ("sensor interval starts at the 5 s spec", "uint32_t intervalMs = SENSOR_UPDATE_INTERVAL_MS;" in read("src/sensor.cpp")),
    ("config POST chunk skips the body slot without a session", 'req->url().equals("/api/config") && !sessionValid(req)' in read("src/web.cpp")),
    ("single firmware artifact: full-flash-4MB only, no migration package", "name: full-flash-4MB" in read(".github/workflows/build.yml") and "ota-migration-4MB" not in read(".github/workflows/build.yml")),
    ("WiFi connect timeout gives each candidate 30 s", "WIFI_CONNECT_TIMEOUT_MS = 30000" in read("src/main.cpp")),
    ("WiFi attempts are cancelled cleanly before a new begin", "WiFi.disconnect(false);\n  WiFi.begin(ssid, pass);" in read("src/main.cpp")),
    ("setup AP uses the station channel", "WiFi.softAP(ssid.c_str(), pw, channel);" in read("src/main.cpp") and "channelOfConfiguredNetwork(cfg)" in read("src/main.cpp") and "lastStationChannel = WiFi.channel();" in read("src/main.cpp")),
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
