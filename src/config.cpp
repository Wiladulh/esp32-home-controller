#include "config.h"
#include "temperature_fan_logic.h"
#include "config_validation_logic.h"
#include <ArduinoJson.h>
#include <math.h>
#include <Preferences.h>
#include <string.h>
#include <stdlib.h>
#include <new>
#include <ctype.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace {
Preferences prefs;
AppConfig current;
bool configLoadFailed = false;  // stored JSON unreadable or rejected: saves are refused
SemaphoreHandle_t configMutex = nullptr;
portMUX_TYPE configMux = portMUX_INITIALIZER_UNLOCKED;
constexpr const char* NS = "cfg";
constexpr const char* KEY = "json";

void copyStr(char* dst, size_t cap, const char* src) {
  strlcpy(dst, src ? src : "", cap);
}

constexpr size_t MAX_CONFIG_NVS_STRING_SIZE = 4000;

// Read NVS through the caller-buffer overload. Arduino-ESP32 3.3.11's
// String-returning overload allocates a variable-length buffer on the stack.
bool readConfigJson(String& output) {
  output = "";
  const size_t length = prefs.getStringLength(KEY);
  if (length == 0) return true;
  if (length > MAX_CONFIG_NVS_STRING_SIZE) {
    Serial.printf("[cfg] NVS config too large: %u bytes\n", (unsigned)length);
    return false;
  }

  // getStringLength() may or may not count the terminating NUL depending on
  // the Arduino-ESP32 release. Allocate one extra byte so the buffer always
  // fits the stored value, then accept any NUL-terminated result that fits.
  const size_t capacity = length + 1;
  char* buffer = static_cast<char*>(malloc(capacity));
  if (!buffer) {
    Serial.printf("[cfg] cannot allocate %u-byte NVS config buffer\n", (unsigned)capacity);
    return false;
  }

  const size_t bytesRead = prefs.getString(KEY, buffer, capacity);
  buffer[capacity - 1] = '\0';
  const size_t textLength = strnlen(buffer, capacity);
  const bool readOk = bytesRead > 0 && textLength > 0 && textLength < capacity;
  if (readOk) output = buffer;
  free(buffer);

  if (!readOk) {
    output = "";
    Serial.printf("[cfg] NVS config read failed: bytes=%u, expected~%u\n",
                  (unsigned)bytesRead, (unsigned)length);
    return false;
  }
  return true;
}

uint64_t configFingerprint(const char* data, size_t length) {
  uint64_t hash = 14695981039346656037ULL;
  for (size_t i = 0; i < length; ++i) {
    hash ^= static_cast<uint8_t>(data[i]);
    hash *= 1099511628211ULL;
  }
  return hash;
}

bool storeConfigString(const char* json) {
  if (!prefs.begin(NS, false)) {
    Serial.println("[cfg] NVS write namespace open failed");
    return false;
  }
  const size_t written = prefs.putString(KEY, json);
  prefs.end();
  return written > 0;
}

// Reads the stored value into `buffer` (reused) and compares length and hash with the
// expected JSON. No second copy of the configuration is allocated.
bool verifyConfigString(char* buffer, size_t capacity, size_t expectedLength,
                        uint64_t expectedFingerprint) {
  if (!prefs.begin(NS, true)) {
    Serial.println("[cfg] NVS read-back namespace open failed");
    return false;
  }
  const size_t bytesRead = prefs.getString(KEY, buffer, capacity);
  prefs.end();
  buffer[capacity - 1] = '\0';
  const size_t storedLength = strnlen(buffer, capacity);
  const bool matches = bytesRead > 0 && storedLength == expectedLength &&
                       configFingerprint(buffer, storedLength) == expectedFingerprint;
  Serial.printf("[cfg] save: expected=%u bytes, read back=%u bytes, match=%d\n",
                (unsigned)expectedLength, (unsigned)storedLength, (int)matches);
  return matches;
}

bool clearLegacyStateNamespace(const char* name) {
  Preferences statePrefs;
  if (!statePrefs.begin(name, false)) {
    Serial.printf("[cfg] cannot open legacy state namespace %s for reset\n", name);
    return false;
  }
  bool hasLegacyState = statePrefs.isKey("state") || statePrefs.isKey("speed") ||
                        statePrefs.isKey("manual") || statePrefs.isKey("max");
  for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
    char key[4];
    snprintf(key, sizeof(key), "s%u", i);
    hasLegacyState = hasLegacyState || statePrefs.isKey(key);
    snprintf(key, sizeof(key), "g%u", i);
    hasLegacyState = hasLegacyState || statePrefs.isKey(key);
    snprintf(key, sizeof(key), "m%u", i);
    hasLegacyState = hasLegacyState || statePrefs.isKey(key);
  }
  for (uint8_t i = 1; i <= FAN_MAX_SPEEDS; ++i) {
    char key[4];
    snprintf(key, sizeof(key), "g%u", i);
    hasLegacyState = hasLegacyState || statePrefs.isKey(key);
  }
  if (!hasLegacyState) {
    statePrefs.end();
    return true;
  }
  const bool cleared = statePrefs.clear();
  statePrefs.end();
  if (!cleared) {
    Serial.printf("[cfg] cannot clear legacy state namespace %s\n", name);
  }
  return cleared;
}

void writeRelay(JsonObject o, const RelayCfg& r, uint8_t index) {
  o["enabled"] = r.enabled;
  if (r.name[0] != '\0') {
    o["name"] = r.name;
  } else {
    o["name"] = "Relay " + String(index + 1);
  }
  o["gpio"] = r.gpio;
  o["button"] = r.buttonGpio;
  o["activeHigh"] = r.activeHigh;
  JsonObject schedule = o["schedule"].to<JsonObject>();
  schedule["enabled"] = r.schedule.enabled;
  schedule["on"] = r.schedule.on;
  schedule["off"] = r.schedule.off;
  JsonObject detector = o["humanDetector"].to<JsonObject>();
  detector["enabled"] = r.humanDetector.enabled;
  detector["gpio"] = r.humanDetector.gpio;
  detector["holdSec"] = r.humanDetector.holdSec;
}

bool checkString(JsonVariantConst value, size_t capacity, const char* field, String& err) {
  if (value.isNull()) return true;
  if (!value.is<const char*>()) {
    err = String(field) + " must be a string";
    return false;
  }
  if (strlen(value.as<const char*>()) >= capacity) {
    err = String(field) + " is too long";
    return false;
  }
  return true;
}

bool checkBool(JsonVariantConst value, const char* field, String& err) {
  if (value.isNull() || value.is<bool>()) return true;
  err = String(field) + " must be boolean";
  return false;
}

bool checkInt(JsonVariantConst value, int minimum, int maximum, const char* field, String& err) {
  if (value.isNull()) return true;
  if (!value.is<int>()) {
    err = String(field) + " must be an integer";
    return false;
  }
  const int number = value.as<int>();
  if (number < minimum || number > maximum) {
    err = String(field) + " is out of range";
    return false;
  }
  return true;
}

// DS18B20 (value 2) is retired. Imports are rejected with a clear message; stored configs
// load it as None so an upgraded device still boots with its other settings intact.
SensorType sensorTypeFrom(uint8_t raw) {
  return raw == LEGACY_SENSOR_TYPE_DS18B20 ? SensorType::None : static_cast<SensorType>(raw);
}

bool checkSensorType(JsonVariantConst value, const char* field, ConfigSource source, String& err) {
  if (!checkInt(value, 0, 4, field, err)) return false;
  if (source == ConfigSource::Import && !value.isNull() && value.as<int>() == LEGACY_SENSOR_TYPE_DS18B20) {
    err = String(field) + " DS18B20 is no longer supported; use DHT11, DHT22 or NTC";
    return false;
  }
  return true;
}

bool checkFloat(JsonVariantConst value, float minimum, float maximum,
                const char* field, String& err) {
  if (value.isNull()) return true;
  if (!value.is<float>()) {
    err = String(field) + " must be a number";
    return false;
  }
  const float number = value.as<float>();
  if (!isfinite(number) || number < minimum || number > maximum) {
    err = String(field) + " is out of range";
    return false;
  }
  return true;
}

bool checkObject(JsonVariantConst value, const char* field, String& err) {
  if (value.isNull() || value.is<JsonObjectConst>()) return true;
  err = String(field) + " must be an object";
  return false;
}

void readRelay(JsonObjectConst o, RelayCfg& r) {
  r.enabled = o["enabled"] | r.enabled;
  if (o["name"].is<const char*>()) copyStr(r.name, sizeof(r.name), o["name"]);
  r.gpio = o["gpio"] | r.gpio;
  r.buttonGpio = o["button"] | r.buttonGpio;
  r.activeHigh = o["activeHigh"] | r.activeHigh;
  JsonObjectConst schedule = o["schedule"];
  if (!schedule.isNull()) {
    r.schedule.enabled = schedule["enabled"] | r.schedule.enabled;
    if (schedule["on"].is<const char*>()) copyStr(r.schedule.on, sizeof(r.schedule.on), schedule["on"]);
    if (schedule["off"].is<const char*>()) copyStr(r.schedule.off, sizeof(r.schedule.off), schedule["off"]);
  }
  JsonObjectConst detector = o["humanDetector"];
  if (!detector.isNull()) {
    r.humanDetector.enabled = detector["enabled"] | r.humanDetector.enabled;
    r.humanDetector.gpio = detector["gpio"] | r.humanDetector.gpio;
    r.humanDetector.holdSec = detector["holdSec"] | r.humanDetector.holdSec;
  }
}
}  // namespace

namespace Config {

void populateConfigJson(JsonDocument& doc, const AppConfig& cfg, bool includeSecrets) {
  doc["pin"] = includeSecrets ? cfg.pin : "";
  doc["apPass"] = includeSecrets ? cfg.apPass : "";
  doc["hostname"] = cfg.hostname;

  JsonObject w = doc["wifi"].to<JsonObject>();
  w["ssid"] = cfg.wifi.ssid;
  w["pass"] = includeSecrets ? cfg.wifi.pass : "";
  w["ssid2"] = cfg.wifi.ssid2;
  w["pass2"] = includeSecrets ? cfg.wifi.pass2 : "";

  JsonObject rtc = doc["rtc"].to<JsonObject>();
  rtc["enabled"] = cfg.rtc.enabled;
  rtc["sda"] = cfg.rtc.sda;
  rtc["scl"] = cfg.rtc.scl;

  JsonObject m = doc["mqtt"].to<JsonObject>();
  m["enabled"] = cfg.mqtt.enabled;
  m["scheme"] = cfg.mqtt.scheme;
  m["host"] = cfg.mqtt.host;
  m["port"] = cfg.mqtt.port;
  m["path"] = cfg.mqtt.path;
  m["user"] = includeSecrets ? cfg.mqtt.user : "";
  m["pass"] = includeSecrets ? cfg.mqtt.pass : "";
  m["prefix"] = cfg.mqtt.topicPrefix;

  JsonArray rel = doc["relays"].to<JsonArray>();
  for (uint8_t i = 0; i < MAX_RELAYS; i++) {
    writeRelay(rel.add<JsonObject>(), cfg.relays[i], i);
  }

  JsonObject f = doc["fan"].to<JsonObject>();
  f["enabled"] = cfg.fan.enabled;
  f["name"] = cfg.fan.name;
  f["maxSpeed"] = cfg.fan.maxSpeed;
  f["activeHigh"] = cfg.fan.activeHigh;
  JsonArray fg = f["speedGpio"].to<JsonArray>();
  for (uint8_t i = 0; i < FAN_MAX_SPEEDS; i++) fg.add(cfg.fan.speedGpio[i]);

  JsonObject automatic = f["temperature"].to<JsonObject>();
  automatic["enabled"] = cfg.fan.temperature.enabled;
  automatic["hysteresisC"] = cfg.fan.temperature.hysteresisC;
  JsonArray automaticSpeeds = automatic["speeds"].to<JsonArray>();
  for (uint8_t i = 0; i < FAN_MAX_SPEEDS; i++) {
    JsonObject speed = automaticSpeeds.add<JsonObject>();
    speed["enabled"] = cfg.fan.temperature.speedEnabled[i];
    speed["thresholdC"] = cfg.fan.temperature.thresholdC[i];
  }

  JsonObject s = doc["sensor"].to<JsonObject>();
  s["type"] = (uint8_t)cfg.sensor.type;
  s["gpio"] = cfg.sensor.gpio;
  s["intervalSec"] = cfg.sensor.intervalSec;
  s["ntcNominalOhms"] = cfg.sensor.ntcNominalOhms;
  s["ntcSeriesOhms"] = cfg.sensor.ntcSeriesOhms;
  s["ntcBeta"] = cfg.sensor.ntcBeta;
  s["ntcReferenceC"] = cfg.sensor.ntcReferenceC;

  JsonObject ledSensor = doc["ledThermalSensor"].to<JsonObject>();
  ledSensor["type"] = (uint8_t)cfg.ledThermalSensor.type;
  ledSensor["gpio"] = cfg.ledThermalSensor.gpio;
  ledSensor["intervalSec"] = cfg.ledThermalSensor.intervalSec;
  ledSensor["ntcNominalOhms"] = cfg.ledThermalSensor.ntcNominalOhms;
  ledSensor["ntcSeriesOhms"] = cfg.ledThermalSensor.ntcSeriesOhms;
  ledSensor["ntcBeta"] = cfg.ledThermalSensor.ntcBeta;
  ledSensor["ntcReferenceC"] = cfg.ledThermalSensor.ntcReferenceC;

  JsonObject oled = doc["oled"].to<JsonObject>();
  oled["enabled"] = cfg.oled.enabled;
  oled["driver"] = (uint8_t)cfg.oled.driver;
  oled["sda"] = cfg.oled.sda;
  oled["scl"] = cfg.oled.scl;
  oled["width"] = cfg.oled.width;
  oled["height"] = cfg.oled.height;
  oled["address"] = cfg.oled.address;

  JsonObject led = doc["ledClock"].to<JsonObject>();
  led["enabled"] = cfg.ledClock.enabled;
  led["gpio"] = cfg.ledClock.gpio;
  led["columns"] = cfg.ledClock.columns;
  led["rows"] = cfg.ledClock.rows;
  led["orientation"] = (uint8_t)cfg.ledClock.orientation;
  led["startCorner"] = (uint8_t)cfg.ledClock.startCorner;
  led["reverseOrder"] = cfg.ledClock.reverseOrder;
  led["scheduleMode"] = (uint8_t)cfg.ledClock.scheduleMode;
  led["scheduleStart"] = cfg.ledClock.scheduleStart;
  led["scheduleEnd"] = cfg.ledClock.scheduleEnd;
  led["colorMode"] = (uint8_t)cfg.ledClock.colorMode;
  led["manualColor"] = cfg.ledClock.manualColor;
  led["brightness"] = cfg.ledClock.brightness;
  led["brightnessScheduleEnabled"] = cfg.ledClock.brightnessScheduleEnabled;
  led["brightnessScheduleStart"] = cfg.ledClock.brightnessScheduleStart;
  led["brightnessScheduleEnd"] = cfg.ledClock.brightnessScheduleEnd;
  led["scheduledBrightnessPercent"] = cfg.ledClock.scheduledBrightnessPercent;
  led["thermalProtectionEnabled"] = cfg.ledClock.thermalProtectionEnabled;
  led["autoColorIntervalSec"] = cfg.ledClock.autoColorIntervalSec;
  led["smoothGradientSpeed"] = cfg.ledClock.smoothGradientSpeed;

  JsonObject alarm = doc["alarm"].to<JsonObject>();
  alarm["enabled"] = cfg.alarm.enabled;
  alarm["gpio"] = cfg.alarm.gpio;
  alarm["buzzerType"] = (uint8_t)cfg.alarm.buzzerType;
  alarm["pattern"] = (uint8_t)cfg.alarm.pattern;
  alarm["activeHigh"] = cfg.alarm.activeHigh;
  alarm["time"] = cfg.alarm.time;
  alarm["daysMask"] = cfg.alarm.daysMask;
  alarm["durationSec"] = cfg.alarm.durationSec;
  alarm["toneHz"] = cfg.alarm.toneHz;

  JsonObject it = doc["itag"].to<JsonObject>();
  it["enabled"] = cfg.itagEnabled;
  it["addr"] = cfg.itagAddr;
}


bool writeJsonFor(const AppConfig& cfg, bool includeSecrets, char* output, size_t capacity,
                  size_t& written) {
  written = 0;
  if (!output || capacity == 0) return false;
  JsonDocument doc;
  populateConfigJson(doc, cfg, includeSecrets);
  if (doc.overflowed()) return false;
  const size_t jsonSize = measureJson(doc);
  if (jsonSize >= capacity) return false;
  written = serializeJson(doc, output, capacity);
  if (written != jsonSize) {
    written = 0;
    return false;
  }
  return true;
}

void begin() {
  if (!configMutex) configMutex = xSemaphoreCreateMutex();
  // A missing namespace is normal on first boot. Do not read through an
  // unopened Preferences handle.
  if (!prefs.begin(NS, true)) {
    current = AppConfig{};
    Serial.println("[cfg] NVS namespace unavailable; using defaults");
    return;
  }
  String json;
  const bool readOk = readConfigJson(json);
  prefs.end();
  if (!readOk) {
    // Unreadable NVS value: run on defaults, but refuse saves so the stored copy is not overwritten.
    configLoadFailed = true;
    current = AppConfig{};
    return;
  }
  if (json.length() == 0) {
    current = AppConfig{};
    return;
  }
  // AppConfig is large. Keep the parsed copy off loopTask's 12 KB stack:
  // Config::begin() calls fromJson(), which has its own validation stack frame.
  AppConfig* loaded = new (std::nothrow) AppConfig{};
  if (!loaded) {
    Serial.println("[cfg] cannot allocate configuration object; saves are refused");
    configLoadFailed = true;
    current = AppConfig{};
    return;
  }

  String err;
  const bool parsed = fromJson(json.c_str(), *loaded, err, ConfigSource::Stored);
  if (parsed) {
    current = *loaded;
  } else {
    Serial.printf("[cfg] stored configuration is invalid: %s; saves are refused until factory reset\n", err.c_str());
    configLoadFailed = true;
    current = AppConfig{};
  }
  delete loaded;
}

AppConfig get() {
  AppConfig snapshot;
  if (configMutex) {
    xSemaphoreTake(configMutex, portMAX_DELAY);
    snapshot = current;
    xSemaphoreGive(configMutex);
  } else {
    portENTER_CRITICAL(&configMux);
    snapshot = current;
    portEXIT_CRITICAL(&configMux);
  }
  return snapshot;
}

const AppConfig& ref() { return current; }

bool loadFailed() { return configLoadFailed; }

// Restart is needed only when a setting is read once by a begin() function (GPIO setup,
// network, MQTT, sensors, LED buffer). Everything else is read live, so saving it keeps
// relay and fan state.
namespace {
bool ledEqual(const LedClockCfg& a, const LedClockCfg& b) {
  return a.enabled == b.enabled && a.gpio == b.gpio && a.columns == b.columns &&
         a.rows == b.rows && a.orientation == b.orientation &&
         a.startCorner == b.startCorner && a.reverseOrder == b.reverseOrder &&
         a.scheduleMode == b.scheduleMode &&
         strcmp(a.scheduleStart, b.scheduleStart) == 0 &&
         strcmp(a.scheduleEnd, b.scheduleEnd) == 0 && a.colorMode == b.colorMode &&
         a.manualColor == b.manualColor && a.brightness == b.brightness &&
         a.brightnessScheduleEnabled == b.brightnessScheduleEnabled &&
         strcmp(a.brightnessScheduleStart, b.brightnessScheduleStart) == 0 &&
         strcmp(a.brightnessScheduleEnd, b.brightnessScheduleEnd) == 0 &&
         a.scheduledBrightnessPercent == b.scheduledBrightnessPercent &&
         a.thermalProtectionEnabled == b.thermalProtectionEnabled &&
         a.autoColorIntervalSec == b.autoColorIntervalSec &&
         a.smoothGradientSpeed == b.smoothGradientSpeed;
}
bool sensorEqual(const SensorCfg& a, const SensorCfg& b) {
  return a.type == b.type && a.gpio == b.gpio && a.intervalSec == b.intervalSec &&
         a.ntcNominalOhms == b.ntcNominalOhms && a.ntcSeriesOhms == b.ntcSeriesOhms &&
         a.ntcBeta == b.ntcBeta && a.ntcReferenceC == b.ntcReferenceC;
}
bool mqttEqual(const MqttCfg& a, const MqttCfg& b) {
  return a.enabled == b.enabled && strcmp(a.scheme, b.scheme) == 0 &&
         strcmp(a.host, b.host) == 0 && a.port == b.port && strcmp(a.path, b.path) == 0 &&
         strcmp(a.user, b.user) == 0 && strcmp(a.pass, b.pass) == 0 &&
         strcmp(a.topicPrefix, b.topicPrefix) == 0;
}
}  // namespace

bool needsRestart(const AppConfig& before, const AppConfig& after) {
  if (strcmp(before.hostname, after.hostname) != 0 || strcmp(before.apPass, after.apPass) != 0 ||
      strcmp(before.wifi.ssid, after.wifi.ssid) != 0 ||
      strcmp(before.wifi.pass, after.wifi.pass) != 0 ||
      strcmp(before.wifi.ssid2, after.wifi.ssid2) != 0 ||
      strcmp(before.wifi.pass2, after.wifi.pass2) != 0 ||
      before.rtc.enabled != after.rtc.enabled ||
      before.rtc.sda != after.rtc.sda || before.rtc.scl != after.rtc.scl ||
      !mqttEqual(before.mqtt, after.mqtt)) return true;
  for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
    const RelayCfg& a = before.relays[i];
    const RelayCfg& b = after.relays[i];
    if (a.enabled != b.enabled || a.gpio != b.gpio || a.buttonGpio != b.buttonGpio ||
        a.activeHigh != b.activeHigh || a.humanDetector.enabled != b.humanDetector.enabled ||
        a.humanDetector.gpio != b.humanDetector.gpio || a.humanDetector.holdSec != b.humanDetector.holdSec) {
      return true;
    }
  }
  if (before.fan.enabled != after.fan.enabled || before.fan.maxSpeed != after.fan.maxSpeed ||
      before.fan.activeHigh != after.fan.activeHigh) return true;
  for (uint8_t i = 0; i < FAN_MAX_SPEEDS; ++i) {
    if (before.fan.speedGpio[i] != after.fan.speedGpio[i]) return true;
  }
  if (!sensorEqual(before.sensor, after.sensor) ||
      !sensorEqual(before.ledThermalSensor, after.ledThermalSensor)) return true;
  if (before.oled.enabled != after.oled.enabled || before.oled.driver != after.oled.driver ||
      before.oled.sda != after.oled.sda || before.oled.scl != after.oled.scl ||
      before.oled.width != after.oled.width || before.oled.height != after.oled.height ||
      before.oled.address != after.oled.address) return true;
  if (before.alarm.enabled != after.alarm.enabled ||
      before.alarm.gpio != after.alarm.gpio ||
      before.alarm.buzzerType != after.alarm.buzzerType ||
      before.alarm.pattern != after.alarm.pattern ||
      before.alarm.activeHigh != after.alarm.activeHigh ||
      strcmp(before.alarm.time, after.alarm.time) != 0 ||
      before.alarm.daysMask != after.alarm.daysMask ||
      before.alarm.durationSec != after.alarm.durationSec ||
      before.alarm.toneHz != after.alarm.toneHz) return true;
  return !ledEqual(before.ledClock, after.ledClock);
}

bool save(const AppConfig& cfg) {
  if (configLoadFailed) {
    Serial.println("[cfg] save refused: stored configuration could not be read; factory reset first");
    return false;
  }
  // Static, not heap: a 4 KB allocation fails once TLS has fragmented the heap.
  static char buffer[MAX_CONFIG_NVS_STRING_SIZE + 1];
  size_t expectedLength = 0;
  if (!writeJsonFor(cfg, true, buffer, sizeof(buffer), expectedLength) ||
      expectedLength == 0 || expectedLength > MAX_CONFIG_NVS_STRING_SIZE) {
    Serial.println("[cfg] serialized config is invalid or too large");
    return false;
  }
  const uint64_t expectedFingerprint = configFingerprint(buffer, expectedLength);
  if (!storeConfigString(buffer)) return false;
  if (!verifyConfigString(buffer, sizeof(buffer), expectedLength, expectedFingerprint)) {
    // Put the running configuration back so NVS and RAM agree after a failed save.
    const AppConfig running = get();
    size_t runningLength = 0;
    if (writeJsonFor(running, true, buffer, sizeof(buffer), runningLength)) {
      storeConfigString(buffer);
    }
    return false;
  }
  if (configMutex) {
    xSemaphoreTake(configMutex, portMAX_DELAY);
    current = cfg;
    xSemaphoreGive(configMutex);
  } else {
    portENTER_CRITICAL(&configMux);
    current = cfg;
    portEXIT_CRITICAL(&configMux);
  }
  return true;
}

bool resetToDefaults() {
  if (!prefs.begin(NS, false)) {
    Serial.println("[cfg] NVS reset namespace open failed");
    return false;
  }
  const bool cleared = prefs.clear();
  const bool empty = cleared && !prefs.isKey(KEY);
  prefs.end();
  if (!empty) {
    Serial.println("[cfg] NVS reset failed; current config retained");
    return false;
  }
  const bool relayStateCleared = clearLegacyStateNamespace("relaystate");
  const bool fanStateCleared = clearLegacyStateNamespace("fanstate");
  if (!relayStateCleared || !fanStateCleared) {
    Serial.println("[cfg] configuration reset; legacy output state cleanup was incomplete");
  }
  configLoadFailed = false;
  if (configMutex) {
    xSemaphoreTake(configMutex, portMAX_DELAY);
    current = AppConfig{};
    xSemaphoreGive(configMutex);
  } else {
    portENTER_CRITICAL(&configMux);
    current = AppConfig{};
    portEXIT_CRITICAL(&configMux);
  }
  return true;
}

bool writeJson(bool includeSecrets, char* output, size_t capacity, size_t& written) {
  return writeJsonFor(get(), includeSecrets, output, capacity, written);
}

// Merges JSON into `out`. Missing keys keep their current value.
// Empty secret fields (pin, wifi pass, mqtt user/pass) keep the stored value,
// because GET never returns secrets.
bool fromJson(const char* json, AppConfig& out, String& err, ConfigSource source) {
  JsonDocument doc;
  DeserializationError e = deserializeJson(doc, json);
  if (e) {
    err = String("invalid json: ") + e.c_str();
    return false;
  }
  if (!doc.is<JsonObjectConst>()) {
    err = "configuration root must be an object";
    return false;
  }

  if (!checkString(doc["pin"], sizeof(out.pin), "pin", err) ||
      !checkString(doc["hostname"], sizeof(out.hostname), "hostname", err) ||
      !checkString(doc["apPass"], sizeof(out.apPass), "apPass", err) ||
      !checkObject(doc["wifi"], "wifi", err) ||
      !checkObject(doc["rtc"], "rtc", err) ||
      !checkObject(doc["mqtt"], "mqtt", err) ||
      !checkObject(doc["fan"], "fan", err) ||
      !checkObject(doc["fan"]["temperature"], "fan.temperature", err) ||
      !checkObject(doc["sensor"], "sensor", err) ||
      !checkObject(doc["ledThermalSensor"], "ledThermalSensor", err) ||
      !checkObject(doc["oled"], "oled", err) ||
      !checkObject(doc["ledClock"], "ledClock", err) ||
      !checkObject(doc["itag"], "itag", err) ||
      !checkObject(doc["alarm"], "alarm", err)) return false;

  if (!checkString(doc["wifi"]["ssid"], 33, "wifi.ssid", err) ||
      !checkString(doc["wifi"]["pass"], sizeof(out.wifi.pass), "wifi.pass", err) ||
      !checkString(doc["wifi"]["ssid2"], sizeof(out.wifi.ssid2), "wifi.ssid2", err) ||
      !checkString(doc["wifi"]["pass2"], sizeof(out.wifi.pass2), "wifi.pass2", err) ||
      !checkBool(doc["wifi"]["clearPass"], "wifi.clearPass", err) ||
      !checkBool(doc["wifi"]["clearPass2"], "wifi.clearPass2", err) ||
      !checkBool(doc["rtc"]["enabled"], "rtc.enabled", err) ||
      !checkInt(doc["rtc"]["sda"], -1, 39, "rtc.sda", err) ||
      !checkInt(doc["rtc"]["scl"], -1, 39, "rtc.scl", err) ||
      !checkString(doc["mqtt"]["scheme"], sizeof(out.mqtt.scheme), "mqtt.scheme", err) ||
      !checkString(doc["mqtt"]["host"], sizeof(out.mqtt.host), "mqtt.host", err) ||
      !checkString(doc["mqtt"]["path"], sizeof(out.mqtt.path), "mqtt.path", err) ||
      !checkString(doc["mqtt"]["user"], sizeof(out.mqtt.user), "mqtt.user", err) ||
      !checkString(doc["mqtt"]["pass"], sizeof(out.mqtt.pass), "mqtt.pass", err) ||
      !checkBool(doc["mqtt"]["clearCredentials"], "mqtt.clearCredentials", err) ||
      !checkString(doc["mqtt"]["prefix"], sizeof(out.mqtt.topicPrefix), "mqtt.prefix", err) ||
      !checkBool(doc["mqtt"]["enabled"], "mqtt.enabled", err) ||
      !checkInt(doc["mqtt"]["port"], 1, 65535, "mqtt.port", err) ||
      !checkBool(doc["fan"]["enabled"], "fan.enabled", err) ||
      !checkString(doc["fan"]["name"], sizeof(out.fan.name), "fan.name", err) ||
      !checkInt(doc["fan"]["maxSpeed"], 2, 3, "fan.maxSpeed", err) ||
      !checkBool(doc["fan"]["activeHigh"], "fan.activeHigh", err) ||
      !checkSensorType(doc["sensor"]["type"], "sensor.type", source, err) ||
      !checkInt(doc["sensor"]["gpio"], -1, 39, "sensor.gpio", err) ||
      !checkInt(doc["sensor"]["intervalSec"], 5, 65535, "sensor.intervalSec", err) ||
      !checkInt(doc["sensor"]["ntcNominalOhms"], 1000, 1000000, "sensor.ntcNominalOhms", err) ||
      !checkInt(doc["sensor"]["ntcSeriesOhms"], 1000, 1000000, "sensor.ntcSeriesOhms", err) ||
      !checkFloat(doc["sensor"]["ntcBeta"], 1000.0f, 6000.0f, "sensor.ntcBeta", err) ||
      !checkFloat(doc["sensor"]["ntcReferenceC"], -20.0f, 100.0f, "sensor.ntcReferenceC", err) ||
      !checkSensorType(doc["ledThermalSensor"]["type"], "ledThermalSensor.type", source, err) ||
      !checkInt(doc["ledThermalSensor"]["gpio"], -1, 39, "ledThermalSensor.gpio", err) ||
      !checkInt(doc["ledThermalSensor"]["intervalSec"], 5, 65535, "ledThermalSensor.intervalSec", err) ||
      !checkInt(doc["ledThermalSensor"]["ntcNominalOhms"], 1000, 1000000, "ledThermalSensor.ntcNominalOhms", err) ||
      !checkInt(doc["ledThermalSensor"]["ntcSeriesOhms"], 1000, 1000000, "ledThermalSensor.ntcSeriesOhms", err) ||
      !checkFloat(doc["ledThermalSensor"]["ntcBeta"], 1000.0f, 6000.0f, "ledThermalSensor.ntcBeta", err) ||
      !checkFloat(doc["ledThermalSensor"]["ntcReferenceC"], -20.0f, 100.0f, "ledThermalSensor.ntcReferenceC", err) ||
      !checkBool(doc["oled"]["enabled"], "oled.enabled", err) ||
      !checkInt(doc["oled"]["driver"], 0, 2, "oled.driver", err) ||
      !checkInt(doc["oled"]["sda"], -1, 39, "oled.sda", err) ||
      !checkInt(doc["oled"]["scl"], -1, 39, "oled.scl", err) ||
      !checkInt(doc["oled"]["width"], 128, 128, "oled.width", err) ||
      !checkInt(doc["oled"]["height"], 32, 64, "oled.height", err) ||
      !checkInt(doc["oled"]["address"], 0x3C, 0x3D, "oled.address", err) ||
      !checkBool(doc["ledClock"]["enabled"], "ledClock.enabled", err) ||
      !checkInt(doc["ledClock"]["gpio"], -1, 39, "ledClock.gpio", err) ||
      !checkInt(doc["ledClock"]["columns"], 1, 32, "ledClock.columns", err) ||
      !checkInt(doc["ledClock"]["rows"], 1, 32, "ledClock.rows", err) ||
      !checkInt(doc["ledClock"]["orientation"], 0, 1, "ledClock.orientation", err) ||
      !checkInt(doc["ledClock"]["startCorner"], 0, 3, "ledClock.startCorner", err) ||
      !checkBool(doc["ledClock"]["reverseOrder"], "ledClock.reverseOrder", err) ||
      !checkInt(doc["ledClock"]["scheduleMode"], 0, 2, "ledClock.scheduleMode", err) ||
      !checkString(doc["ledClock"]["scheduleStart"], 6, "ledClock.scheduleStart", err) ||
      !checkString(doc["ledClock"]["scheduleEnd"], 6, "ledClock.scheduleEnd", err) ||
      !checkInt(doc["ledClock"]["colorMode"], 0, 2, "ledClock.colorMode", err) ||
      !checkInt(doc["ledClock"]["manualColor"], 0, 0xFFFFFF, "ledClock.manualColor", err) ||
      !checkInt(doc["ledClock"]["brightness"], 3, 100, "ledClock.brightness", err) ||
      !checkBool(doc["ledClock"]["brightnessScheduleEnabled"], "ledClock.brightnessScheduleEnabled", err) ||
      !checkString(doc["ledClock"]["brightnessScheduleStart"], 6, "ledClock.brightnessScheduleStart", err) ||
      !checkString(doc["ledClock"]["brightnessScheduleEnd"], 6, "ledClock.brightnessScheduleEnd", err) ||
      !checkInt(doc["ledClock"]["scheduledBrightnessPercent"], 5, 100, "ledClock.scheduledBrightnessPercent", err) ||
      !checkBool(doc["ledClock"]["thermalProtectionEnabled"], "ledClock.thermalProtectionEnabled", err) ||
      !checkInt(doc["ledClock"]["autoColorIntervalSec"], 5, 3600, "ledClock.autoColorIntervalSec", err) ||
      !checkInt(doc["ledClock"]["smoothGradientSpeed"], 1, 10, "ledClock.smoothGradientSpeed", err) ||
      !checkBool(doc["alarm"]["enabled"], "alarm.enabled", err) ||
      !checkInt(doc["alarm"]["gpio"], -1, 39, "alarm.gpio", err) ||
      !checkInt(doc["alarm"]["buzzerType"], 0, 1, "alarm.buzzerType", err) ||
      !checkInt(doc["alarm"]["pattern"], 0, 3, "alarm.pattern", err) ||
      !checkBool(doc["alarm"]["activeHigh"], "alarm.activeHigh", err) ||
      !checkString(doc["alarm"]["time"], 6, "alarm.time", err) ||
      !checkInt(doc["alarm"]["daysMask"], 0, 127, "alarm.daysMask", err) ||
      !checkInt(doc["alarm"]["durationSec"], 1, 300, "alarm.durationSec", err) ||
      !checkInt(doc["alarm"]["toneHz"], 200, 5000, "alarm.toneHz", err) ||
      !checkBool(doc["itag"]["enabled"], "itag.enabled", err) ||
      !checkString(doc["itag"]["addr"], sizeof(out.itagAddr), "itag.addr", err)) return false;

  JsonObjectConst temperature = doc["fan"]["temperature"];
  if (!temperature.isNull()) {
    if (!checkBool(temperature["enabled"], "fan.temperature.enabled", err) ||
        !checkFloat(temperature["hysteresisC"], 0.0f, 20.0f,
                    "fan.temperature.hysteresisC", err)) return false;
    JsonVariantConst speedValues = temperature["speeds"];
    if (!speedValues.isNull()) {
      if (!speedValues.is<JsonArrayConst>()) {
        err = "fan.temperature.speeds must be an array";
        return false;
      }
      JsonArrayConst speeds = speedValues.as<JsonArrayConst>();
      if (speeds.size() > FAN_MAX_SPEEDS) {
        err = "too many temperature speed entries";
        return false;
      }
      for (JsonVariantConst speed : speeds) {
        if (!speed.is<JsonObjectConst>()) {
          err = "each temperature speed must be an object";
          return false;
        }
        JsonObjectConst item = speed.as<JsonObjectConst>();
        if (!checkBool(item["enabled"], "fan.temperature.speed.enabled", err) ||
            !checkFloat(item["thresholdC"], -40.0f, 125.0f,
                        "fan.temperature.speed.thresholdC", err)) return false;
      }
    }
  }

  JsonObjectConst ledInput = doc["ledClock"];
  if (!ledInput.isNull()) {
    const int columns = ledInput["columns"] | out.ledClock.columns;
    const int rows = ledInput["rows"] | out.ledClock.rows;
    if (columns * rows > 256) {
      err = "ledClock matrix is limited to 256 LEDs (columns x rows)";
      return false;
    }
    const int scheduleMode = ledInput["scheduleMode"] | (uint8_t)out.ledClock.scheduleMode;
    const char* start = ledInput["scheduleStart"] | out.ledClock.scheduleStart;
    const char* end = ledInput["scheduleEnd"] | out.ledClock.scheduleEnd;
    const bool brightnessScheduleEnabled = ledInput["brightnessScheduleEnabled"] | out.ledClock.brightnessScheduleEnabled;
    const char* brightnessStart = ledInput["brightnessScheduleStart"] | out.ledClock.brightnessScheduleStart;
    const char* brightnessEnd = ledInput["brightnessScheduleEnd"] | out.ledClock.brightnessScheduleEnd;
    auto validClockTime = [](const char* value) {
      if (!value || strlen(value) != 5 || value[2] != ':') return false;
      if (value[0] < '0' || value[0] > '2' || value[1] < '0' || value[1] > '9' ||
          value[3] < '0' || value[3] > '5' || value[4] < '0' || value[4] > '9') return false;
      return ((value[0] - '0') * 10 + value[1] - '0') < 24;
    };
    if (!validClockTime(start) || !validClockTime(end) ||
        (scheduleMode == 1 && strcmp(start, end) == 0)) {
      err = "ledClock schedule requires valid, different HH:MM times";
      return false;
    }
    if (!validClockTime(brightnessStart) || !validClockTime(brightnessEnd) ||
        (brightnessScheduleEnabled && strcmp(brightnessStart, brightnessEnd) == 0)) {
      err = "LED brightness schedule requires valid, different HH:MM times";
      return false;
    }
    const int ledGpio = ledInput["gpio"] | out.ledClock.gpio;
    const bool enabled = ledInput["enabled"] | out.ledClock.enabled;
    if (enabled && ledGpio < 0) {
      err = "LED Clock requires a data GPIO";
      return false;
    }
    if (enabled && (columns < 3 || rows < 3 || (columns < 5 && rows < 5))) {
      err = "LED Clock needs at least 3 columns, 3 rows, and 5 pixels on one side";
      return false;
    }
  }

  if (!doc["oled"]["height"].isNull()) {
    const int oledHeight = doc["oled"]["height"].as<int>();
    if (oledHeight != 32 && oledHeight != 64) {
      err = "oled.height must be 32 or 64";
      return false;
    }
  }

  if (!doc["wifi"]["pass"].isNull() && doc["wifi"]["pass"].is<const char*>() &&
      strlen(doc["wifi"]["pass"].as<const char*>()) > 0 &&
      strlen(doc["wifi"]["pass"].as<const char*>()) < 8) {
    err = "WiFi password must be empty or 8 to 63 characters";
    return false;
  }
  if (!doc["wifi"]["pass2"].isNull() && doc["wifi"]["pass2"].is<const char*>() &&
      strlen(doc["wifi"]["pass2"].as<const char*>()) > 0 &&
      strlen(doc["wifi"]["pass2"].as<const char*>()) < 8) {
    err = "Backup WiFi password must be empty or 8 to 63 characters";
    return false;
  }
  JsonVariantConst relaysValue = doc["relays"];
  if (!relaysValue.isNull()) {
    if (!relaysValue.is<JsonArrayConst>()) {
      err = "relays must be an array";
      return false;
    }
    JsonArrayConst relays = relaysValue.as<JsonArrayConst>();
    if (relays.size() > MAX_RELAYS) {
      err = "too many relays";
      return false;
    }
    for (JsonVariantConst relay : relays) {
      if (!relay.is<JsonObjectConst>()) {
        err = "each relay must be an object";
        return false;
      }
      JsonObjectConst item = relay.as<JsonObjectConst>();
      if (!checkBool(item["enabled"], "relay.enabled", err) ||
          !checkString(item["name"], NAME_LEN, "relay.name", err) ||
          !checkInt(item["gpio"], -1, 39, "relay.gpio", err) ||
          !checkInt(item["button"], -1, 39, "relay.button", err) ||
          !checkBool(item["activeHigh"], "relay.activeHigh", err) ||
          !checkObject(item["schedule"], "relay.schedule", err) ||
          !checkObject(item["humanDetector"], "relay.humanDetector", err) ||
          !checkBool(item["schedule"]["enabled"], "relay.schedule.enabled", err) ||
          !checkString(item["schedule"]["on"], 6, "relay.schedule.on", err) ||
          !checkString(item["schedule"]["off"], 6, "relay.schedule.off", err) ||
          !checkBool(item["humanDetector"]["enabled"], "relay.humanDetector.enabled", err) ||
          !checkInt(item["humanDetector"]["gpio"], -1, 39, "relay.humanDetector.gpio", err) ||
          !checkInt(item["humanDetector"]["holdSec"], 1, 3600, "relay.humanDetector.holdSec", err)) return false;
    }
  }

  JsonVariantConst speedPinsValue = doc["fan"]["speedGpio"];
  if (!speedPinsValue.isNull()) {
    if (!speedPinsValue.is<JsonArrayConst>()) {
      err = "fan.speedGpio must be an array";
      return false;
    }
    JsonArrayConst speedPins = speedPinsValue.as<JsonArrayConst>();
    if (speedPins.size() > FAN_MAX_SPEEDS) {
      err = "too many fan GPIO entries";
      return false;
    }
    for (JsonVariantConst pin : speedPins) {
      if (!checkInt(pin, -1, 39, "fan.speedGpio", err)) return false;
    }
  }

  if (doc["itag"]["addr"].is<const char*>() && strlen(doc["itag"]["addr"].as<const char*>()) > 0) {
    const char* address = doc["itag"]["addr"].as<const char*>();
    if (strlen(address) != 17) {
      err = "itag.addr must be a MAC address";
      return false;
    }
    for (size_t i = 0; i < 17; ++i) {
      if (i % 3 == 2) {
        if (address[i] != ':') {
          err = "itag.addr must be a colon-separated MAC address";
          return false;
        }
      } else if (!isxdigit(static_cast<unsigned char>(address[i]))) {
        err = "itag.addr contains invalid hexadecimal characters";
        return false;
      }
    }
  }

  if (doc["pin"].is<const char*>()) {
    const char* p = doc["pin"];
    if (strlen(p) > 0) {
      if (strlen(p) != 6) { err = "pin must be 6 digits"; return false; }
      for (const char* c = p; *c; c++) {
        if (*c < '0' || *c > '9') { err = "pin must be digits"; return false; }
      }
      copyStr(out.pin, sizeof(out.pin), p);
    }
  }
  if (doc["hostname"].is<const char*>()) copyStr(out.hostname, sizeof(out.hostname), doc["hostname"]);
  if (doc["apPass"].is<const char*>()) {
    const char* ap = doc["apPass"];
    size_t n = strlen(ap);
    if (n > 0) {  // empty keeps the stored password
      if (n < 8 || n > 63) { err = "AP password must be 8 to 63 characters"; return false; }
      copyStr(out.apPass, sizeof(out.apPass), ap);
    }
  }

  JsonObjectConst w = doc["wifi"];
  if (!w.isNull()) {
    if (w["ssid"].is<const char*>()) copyStr(out.wifi.ssid, sizeof(out.wifi.ssid), w["ssid"]);
    if (w["clearPass"] | false) {
      out.wifi.pass[0] = '\0';
    } else if (w["pass"].is<const char*>() && strlen(w["pass"]) > 0) {
      copyStr(out.wifi.pass, sizeof(out.wifi.pass), w["pass"]);
    }
    if (w["ssid2"].is<const char*>()) copyStr(out.wifi.ssid2, sizeof(out.wifi.ssid2), w["ssid2"]);
    if (out.wifi.ssid2[0] == '\0' || (w["clearPass2"] | false)) {
      out.wifi.pass2[0] = '\0';
    } else if (w["pass2"].is<const char*>() && strlen(w["pass2"]) > 0) {
      copyStr(out.wifi.pass2, sizeof(out.wifi.pass2), w["pass2"]);
    }
  }

  JsonObjectConst rtc = doc["rtc"];
  if (!rtc.isNull()) {
    out.rtc.enabled = rtc["enabled"] | out.rtc.enabled;
    out.rtc.sda = rtc["sda"] | out.rtc.sda;
    out.rtc.scl = rtc["scl"] | out.rtc.scl;
  }

  JsonObjectConst m = doc["mqtt"];
  if (!m.isNull()) {
    out.mqtt.enabled = m["enabled"] | out.mqtt.enabled;
    if (m["scheme"].is<const char*>()) {
      const char* sc = m["scheme"];
      if (strcmp(sc, "wss") && strcmp(sc, "ws") && strcmp(sc, "mqtts") && strcmp(sc, "mqtt")) {
        err = "mqtt scheme must be wss, ws, mqtts or mqtt";
        return false;
      }
      copyStr(out.mqtt.scheme, sizeof(out.mqtt.scheme), sc);
    }
    if (m["host"].is<const char*>()) copyStr(out.mqtt.host, sizeof(out.mqtt.host), m["host"]);
    out.mqtt.port = m["port"] | out.mqtt.port;
    if (m["path"].is<const char*>()) copyStr(out.mqtt.path, sizeof(out.mqtt.path), m["path"]);
    if (m["clearCredentials"] | false) {
      out.mqtt.user[0] = '\0';
      out.mqtt.pass[0] = '\0';
    } else {
      if (m["user"].is<const char*>() && strlen(m["user"]) > 0)
        copyStr(out.mqtt.user, sizeof(out.mqtt.user), m["user"]);
      if (m["pass"].is<const char*>() && strlen(m["pass"]) > 0)
        copyStr(out.mqtt.pass, sizeof(out.mqtt.pass), m["pass"]);
    }
    if (m["prefix"].is<const char*>()) copyStr(out.mqtt.topicPrefix, sizeof(out.mqtt.topicPrefix), m["prefix"]);
  }

  JsonArrayConst rel = doc["relays"];
  if (!rel.isNull()) {
    uint8_t i = 0;
    for (JsonObjectConst r : rel) {
      if (i >= MAX_RELAYS) break;
      readRelay(r, out.relays[i]);
      i++;
    }
  }

  JsonObjectConst f = doc["fan"];
  if (!f.isNull()) {
    out.fan.enabled = f["enabled"] | out.fan.enabled;
    if (f["name"].is<const char*>()) copyStr(out.fan.name, sizeof(out.fan.name), f["name"]);
    out.fan.maxSpeed = f["maxSpeed"] | out.fan.maxSpeed;
    out.fan.activeHigh = f["activeHigh"] | out.fan.activeHigh;
    JsonArrayConst fg = f["speedGpio"];
    if (!fg.isNull()) {
      uint8_t i = 0;
      for (JsonVariantConst v : fg) {
        if (i >= FAN_MAX_SPEEDS) break;
        out.fan.speedGpio[i++] = v.as<int8_t>();
      }
    }
    JsonObjectConst automatic = f["temperature"];
    if (!automatic.isNull()) {
      out.fan.temperature.enabled = automatic["enabled"] | out.fan.temperature.enabled;
      out.fan.temperature.hysteresisC = automatic["hysteresisC"] | out.fan.temperature.hysteresisC;
      JsonArrayConst speeds = automatic["speeds"];
      if (!speeds.isNull()) {
        uint8_t i = 0;
        for (JsonObjectConst speed : speeds) {
          if (i >= FAN_MAX_SPEEDS) break;
          out.fan.temperature.speedEnabled[i] = speed["enabled"] | out.fan.temperature.speedEnabled[i];
          out.fan.temperature.thresholdC[i] = speed["thresholdC"] | out.fan.temperature.thresholdC[i];
          ++i;
        }
      }
    }
  }

  JsonObjectConst s = doc["sensor"];
  if (!s.isNull()) {
    out.sensor.type = sensorTypeFrom(s["type"] | (uint8_t)out.sensor.type);
    out.sensor.gpio = s["gpio"] | out.sensor.gpio;
    out.sensor.intervalSec = s["intervalSec"] | out.sensor.intervalSec;
    out.sensor.ntcNominalOhms = s["ntcNominalOhms"] | out.sensor.ntcNominalOhms;
    out.sensor.ntcSeriesOhms = s["ntcSeriesOhms"] | out.sensor.ntcSeriesOhms;
    out.sensor.ntcBeta = s["ntcBeta"] | out.sensor.ntcBeta;
    out.sensor.ntcReferenceC = s["ntcReferenceC"] | out.sensor.ntcReferenceC;
  }

  JsonObjectConst ledSensor = doc["ledThermalSensor"];
  if (!ledSensor.isNull()) {
    out.ledThermalSensor.type = sensorTypeFrom(ledSensor["type"] | (uint8_t)out.ledThermalSensor.type);
    out.ledThermalSensor.gpio = ledSensor["gpio"] | out.ledThermalSensor.gpio;
    out.ledThermalSensor.intervalSec = ledSensor["intervalSec"] | out.ledThermalSensor.intervalSec;
    out.ledThermalSensor.ntcNominalOhms = ledSensor["ntcNominalOhms"] | out.ledThermalSensor.ntcNominalOhms;
    out.ledThermalSensor.ntcSeriesOhms = ledSensor["ntcSeriesOhms"] | out.ledThermalSensor.ntcSeriesOhms;
    out.ledThermalSensor.ntcBeta = ledSensor["ntcBeta"] | out.ledThermalSensor.ntcBeta;
    out.ledThermalSensor.ntcReferenceC = ledSensor["ntcReferenceC"] | out.ledThermalSensor.ntcReferenceC;
  }

  JsonObjectConst oled = doc["oled"];
  if (!oled.isNull()) {
    out.oled.enabled = oled["enabled"] | out.oled.enabled;
    out.oled.driver = (OledDriver)(oled["driver"] | (uint8_t)out.oled.driver);
    out.oled.sda = oled["sda"] | out.oled.sda;
    out.oled.scl = oled["scl"] | out.oled.scl;
    out.oled.width = oled["width"] | out.oled.width;
    out.oled.height = oled["height"] | out.oled.height;
    out.oled.address = oled["address"] | out.oled.address;
  }

  if (out.rtc.enabled && !out.oled.enabled &&
      (out.rtc.sda < 0 || out.rtc.scl < 0 || out.rtc.sda == out.rtc.scl)) {
    err = "RTC requires two different SDA and SCL GPIO pins when OLED is disabled";
    return false;
  }

  JsonObjectConst led = doc["ledClock"];
  if (!led.isNull()) {
    out.ledClock.enabled = led["enabled"] | out.ledClock.enabled;
    out.ledClock.gpio = led["gpio"] | out.ledClock.gpio;
    out.ledClock.columns = led["columns"] | out.ledClock.columns;
    out.ledClock.rows = led["rows"] | out.ledClock.rows;
    const uint8_t legacyStartCorner = led["startCorner"] | (uint8_t)out.ledClock.startCorner;
    const uint8_t savedOrientation = led["orientation"] | static_cast<uint8_t>(out.ledClock.orientation);
    out.ledClock.orientation = savedOrientation <= static_cast<uint8_t>(LedOrientation::Landscape)
                                   ? static_cast<LedOrientation>(savedOrientation)
                                   : LedOrientation::Landscape;
    // The LED chain origin is fixed to the verified physical mapping.
    out.ledClock.startCorner = LedStartCorner::TopLeft;
    out.ledClock.reverseOrder = false;
    out.ledClock.scheduleMode = (LedScheduleMode)(led["scheduleMode"] | (uint8_t)out.ledClock.scheduleMode);
    if (led["scheduleStart"].is<const char*>()) copyStr(out.ledClock.scheduleStart, sizeof(out.ledClock.scheduleStart), led["scheduleStart"]);
    if (led["scheduleEnd"].is<const char*>()) copyStr(out.ledClock.scheduleEnd, sizeof(out.ledClock.scheduleEnd), led["scheduleEnd"]);
    const uint8_t savedColorMode = led["colorMode"] | (uint8_t)out.ledClock.colorMode;
    const bool hasSmoothGradientSetting = !led["smoothGradientSpeed"].isNull();
    const uint8_t normalizedColorMode =
        savedColorMode == 2 && !hasSmoothGradientSetting
            ? static_cast<uint8_t>(LedColorMode::Manual)
            : (savedColorMode > 2 ? static_cast<uint8_t>(LedColorMode::Manual) : savedColorMode);
    out.ledClock.colorMode = static_cast<LedColorMode>(normalizedColorMode);
    out.ledClock.manualColor = led["manualColor"] | out.ledClock.manualColor;
    int brightnessPercent = led["brightness"] | out.ledClock.brightness;
    if (brightnessPercent < 3) brightnessPercent = 3;
    if (brightnessPercent > 100) brightnessPercent = 100;
    out.ledClock.brightness = static_cast<uint8_t>(brightnessPercent);
    out.ledClock.brightnessScheduleEnabled = led["brightnessScheduleEnabled"] | out.ledClock.brightnessScheduleEnabled;
    if (led["brightnessScheduleStart"].is<const char*>()) copyStr(out.ledClock.brightnessScheduleStart, sizeof(out.ledClock.brightnessScheduleStart), led["brightnessScheduleStart"]);
    if (led["brightnessScheduleEnd"].is<const char*>()) copyStr(out.ledClock.brightnessScheduleEnd, sizeof(out.ledClock.brightnessScheduleEnd), led["brightnessScheduleEnd"]);
    out.ledClock.scheduledBrightnessPercent = led["scheduledBrightnessPercent"] | out.ledClock.scheduledBrightnessPercent;
    out.ledClock.thermalProtectionEnabled = led["thermalProtectionEnabled"] | out.ledClock.thermalProtectionEnabled;
    out.ledClock.autoColorIntervalSec = led["autoColorIntervalSec"] | out.ledClock.autoColorIntervalSec;
    out.ledClock.smoothGradientSpeed = led["smoothGradientSpeed"] | out.ledClock.smoothGradientSpeed;
  }

  JsonObjectConst alarm = doc["alarm"];
  if (!alarm.isNull()) {
    out.alarm.enabled = alarm["enabled"] | out.alarm.enabled;
    out.alarm.gpio = alarm["gpio"] | out.alarm.gpio;
    out.alarm.buzzerType = static_cast<BuzzerType>(alarm["buzzerType"] | static_cast<uint8_t>(out.alarm.buzzerType));
    out.alarm.pattern = static_cast<AlarmPattern>(alarm["pattern"] | static_cast<uint8_t>(out.alarm.pattern));
    out.alarm.activeHigh = alarm["activeHigh"] | out.alarm.activeHigh;
    if (alarm["time"].is<const char*>()) copyStr(out.alarm.time, sizeof(out.alarm.time), alarm["time"]);
    out.alarm.daysMask = alarm["daysMask"] | out.alarm.daysMask;
    out.alarm.durationSec = alarm["durationSec"] | out.alarm.durationSec;
    out.alarm.toneHz = alarm["toneHz"] | out.alarm.toneHz;
  }

  // Migrate legacy configurations that had no separate LED sensor: they reused the room sensor.
  // New configurations keep the two sensor roles fully independent.
  if (doc["ledThermalSensor"].isNull() && out.ledClock.thermalProtectionEnabled) {
    out.ledThermalSensor = out.sensor;
  }

  // The 75 C cutoff must be checked against the sensor that will actually be stored, so this
  // runs after the migration above. Only a calibrated NTC is accepted for the cutoff.
  if (out.ledClock.enabled && out.ledClock.thermalProtectionEnabled &&
      out.ledThermalSensor.type != SensorType::Ntc) {
    if (source == ConfigSource::Import) {
      err = "LED thermal protection requires a calibrated NTC; DHT11/DHT22 are not accepted for the 75 C cutoff";
      return false;
    }
    // A stored config without an NTC keeps the cutoff enabled. Thermal protection then fails safe:
    // the LED output stays off until a calibrated NTC is configured, instead of running unprotected.
    Serial.println("[cfg] LED thermal protection on but no NTC configured: LED output stays off until one is set");
  }

  JsonObjectConst it = doc["itag"];
  if (!it.isNull()) {
    out.itagEnabled = it["enabled"] | out.itagEnabled;
    if (it["addr"].is<const char*>()) copyStr(out.itagAddr, sizeof(out.itagAddr), it["addr"]);
  }

  auto isBlank = [](const char* value) {
    for (const char* p = value; *p; ++p) {
      if (!isspace(static_cast<unsigned char>(*p))) return false;
    }
    return true;
  };

  if (!ConfigValidationLogic::validNtcParameters(out.sensor.ntcNominalOhms,
                                                  out.sensor.ntcSeriesOhms,
                                                  out.sensor.ntcBeta,
                                                  out.sensor.ntcReferenceC)) {
    err = "sensor NTC parameters are out of range";
    return false;
  }
  if (!ConfigValidationLogic::validNtcParameters(out.ledThermalSensor.ntcNominalOhms,
                                                  out.ledThermalSensor.ntcSeriesOhms,
                                                  out.ledThermalSensor.ntcBeta,
                                                  out.ledThermalSensor.ntcReferenceC)) {
    err = "LED thermal sensor NTC parameters are out of range";
    return false;
  }
  if (out.ledClock.enabled &&
      !ConfigValidationLogic::validLandscapeMatrix(out.ledClock.columns, out.ledClock.rows)) {
    err = "landscape LED matrix requires at least 8 columns, 22 rows and at most 256 LEDs";
    return false;
  }
  if (isBlank(out.hostname)) {
    err = "hostname must not be empty";
    return false;
  }
  if (isBlank(out.mqtt.host)) out.mqtt.host[0] = '\0';
  if (out.alarm.enabled) {
    auto validAlarmTime = [](const char* value) {
      if (!value || strlen(value) != 5 || value[2] != ':') return false;
      if (value[0] < '0' || value[0] > '2' || value[1] < '0' || value[1] > '9' ||
          value[3] < '0' || value[3] > '5' || value[4] < '0' || value[4] > '9') return false;
      return ((value[0] - '0') * 10 + value[1] - '0') < 24;
    };
    const uint8_t alarmPattern = static_cast<uint8_t>(out.alarm.pattern);
    const uint8_t buzzerType = static_cast<uint8_t>(out.alarm.buzzerType);
    if (!ConfigValidationLogic::validAlarmPattern(alarmPattern, buzzerType)) {
      err = "local alarm pattern or buzzer type is unsupported";
      return false;
    }
    if (out.alarm.pattern == AlarmPattern::Retro8Bit &&
        out.alarm.buzzerType != BuzzerType::Passive) {
      err = "retro 8-bit melody requires a passive buzzer";
      return false;
    }
    if (!validAlarmTime(out.alarm.time) || out.alarm.daysMask == 0 ||
        out.alarm.durationSec < 1 || out.alarm.durationSec > 300 ||
        out.alarm.toneHz < 200 || out.alarm.toneHz > 5000) {
      err = "local alarm requires valid time, at least one day, duration 1..300 seconds and tone 200..5000 Hz";
      return false;
    }
    if (out.alarm.gpio < 0) {
      err = "local alarm requires a buzzer GPIO";
      return false;
    }
  }

  if (out.itagEnabled && isBlank(out.itagAddr)) {
    err = "itag.addr is required when iTag is enabled";
    return false;
  }

  TemperatureFanLogic::Config temperatureLogic;
  temperatureLogic.maxSpeed = out.fan.maxSpeed;
  temperatureLogic.hysteresisC = out.fan.temperature.hysteresisC;
  bool hasAutomaticSpeed = false;
  for (uint8_t i = 0; i < FAN_MAX_SPEEDS; ++i) {
    temperatureLogic.enabled[i] = out.fan.temperature.speedEnabled[i];
    temperatureLogic.thresholdC[i] = out.fan.temperature.thresholdC[i];
    hasAutomaticSpeed = hasAutomaticSpeed || out.fan.temperature.speedEnabled[i];
  }
  if (!TemperatureFanLogic::validConfig(temperatureLogic)) {
    err = "fan temperature thresholds must be valid and strictly increase by speed";
    return false;
  }
  if (out.fan.temperature.enabled &&
      (!out.fan.enabled || out.sensor.type == SensorType::None ||
       out.sensor.gpio < 0 || !hasAutomaticSpeed)) {
    err = "temperature automation requires an enabled fan, a configured sensor GPIO and at least one enabled speed";
    return false;
  }

  return true;
}

}  // namespace Config
