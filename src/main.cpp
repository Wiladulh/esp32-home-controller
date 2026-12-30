// ESP32 Home Controller
// Boot order: config -> GPIO validation -> outputs OFF -> WiFi (STA, AP fallback)
//             -> NTP -> MQTT (WSS, bundle verification) -> WebUI -> iTag / sensor.
#include <Arduino.h>
#include <WiFi.h>
#include <Wire.h>
#include <memory>
#include <new>
#include <LittleFS.h>
#include <esp_chip_info.h>
#include <esp_flash.h>
#include <esp_heap_caps.h>
#include <esp_ota_ops.h>
#include <time.h>
#include <driver/gpio.h>
#include <string.h>
#include "config.h"
#include "gpio_map.h"
#include "relay.h"
#include "fan.h"
#include "sensor.h"
#include "temperature_fan.h"
#include "presence.h"
#include "schedule.h"
#include "itag.h"
#include "mqtt.h"
#include "web.h"
#include "oled_clock.h"
#include "led_clock.h"
#include "ota.h"
#include "alarm.h"
#include "time_service.h"
#include <freertos/task.h>
#include <freertos/queue.h>

// Defer Arduino core's automatic OTA confirmation until application and matching LittleFS checks pass.
extern "C" bool verifyRollbackLater(void) { return true; }

namespace {
// A full association plus DHCP can take well over 15 s on a weak signal. Each candidate gets
// this long before the device moves on; the attempt is cancelled cleanly, not restarted.
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 30000;
constexpr uint32_t WIFI_RETRY_MS = 60000;
constexpr uint32_t WIFI_PRIMARY_SCAN_INTERVAL_MS = 60000;
constexpr uint32_t NTP_TIMEOUT_MS = 30000;
constexpr uint32_t FACTORY_RESET_HOLD_MS = 5000;
constexpr uint8_t FACTORY_RESET_PIN = 0;   // BOOT button on DevKit boards

enum class NetState { Connecting, Online };
enum class WifiTarget : uint8_t { Primary, Secondary };
uint8_t lastStationChannel = 0;  // 0 until the station has been online once
NetState net = NetState::Connecting;
WifiTarget wifiTarget = WifiTarget::Primary;
bool apActive = false;
bool wifiAttemptActive = false;
bool stationOnline = false;
bool primaryScanActive = false;
bool ntpStarted = false;
uint32_t wifiAttemptStartedMs = 0;
uint32_t wifiRetryAtMs = 0;
uint32_t primaryScanAtMs = 0;
uint32_t timeWaitStartMs = 0;
bool timeSynced = false;
bool mqttStarted = false;
uint32_t mqttRetryAtMs = 0;
constexpr uint32_t MQTT_RETRY_MS = 5000;
bool safeMode = false;
uint32_t resetHoldStart = 0;
bool otaVerificationPending = false;
bool otaBootHealthy = false;
uint32_t otaVerificationAtMs = 0;

struct SensorTelemetry {
  float temperature = 0.0f;
  float humidity = 0.0f;
  bool hasHumidity = false;
};
QueueHandle_t sensorTelemetryQueue = nullptr;
TaskHandle_t sensorTaskHandle = nullptr;
bool sensorTaskRunning = false;
constexpr uint32_t SENSOR_TASK_STACK_BYTES = 6144;
constexpr UBaseType_t SENSOR_TASK_PRIORITY = 1;
constexpr BaseType_t SENSOR_TASK_CORE = 0;
constexpr uint32_t SENSOR_TASK_PERIOD_MS = 10;
portMUX_TYPE sensorTaskMetricMux = portMUX_INITIALIZER_UNLOCKED;
uint32_t sensorTaskMaxUs = 0;
uint64_t sensorTaskTotalUs = 0;
uint32_t sensorTaskSamples = 0;
volatile int8_t sensorTaskCore = -1;

struct TickMetric {
  const char* name;
  uint32_t maxUs = 0;
  uint64_t totalUs = 0;
  uint32_t samples = 0;
};

TickMetric tickMetrics[] = {
    {"factory_reset"}, {"network"}, {"mqtt"}, {"relay"}, {"fan"},
    {"sensor"}, {"itag"}, {"temperature_fan"}, {"presence"},
    {"schedule"}, {"alarm"}, {"web"}, {"oled"}, {"led"}, {"sensor_mqtt"}};

template <typename Fn>
void measureTick(TickMetric& metric, Fn&& fn) {
  const uint32_t started = micros();
  fn();
  const uint32_t elapsed = micros() - started;
  if (elapsed > metric.maxUs) metric.maxUs = elapsed;
  metric.totalUs += elapsed;
  ++metric.samples;
}


void logChipInfo() {
  esp_chip_info_t info;
  esp_chip_info(&info);
  Serial.printf("Chip: %s rev %d, cores %d\n", ESP.getChipModel(), info.revision, info.cores);
  Serial.printf("Flash: %u bytes, PSRAM: %s\n", ESP.getFlashChipSize(), psramFound() ? "yes" : "no");
  if (psramFound()) {
    Serial.println("WARNING: PSRAM detected (WROVER). GPIO16/17 may be in use by PSRAM.");
  }
  if (ESP.getFlashChipSize() < 4UL * 1024 * 1024) {
    Serial.println("ERROR: flash smaller than 4 MB, partition table will not fit.");
  }
}

// Channel the configured network uses, found with one short scan. The setup AP must use the same
// channel as the station, otherwise the station cannot reconnect while the AP is up.
uint8_t channelOfConfiguredNetwork(const AppConfig& cfg) {
  if (WiFi.scanComplete() == WIFI_SCAN_RUNNING) return 0;  // async scan in progress; do not disturb it
  const char* wanted[2] = {cfg.wifi.ssid, cfg.wifi.ssid2};
  for (const char* ssid : wanted) {
    if (!ssid[0]) continue;
    const int16_t count = WiFi.scanNetworks(false, true, false, 120, 0, ssid);
    uint8_t channel = 0;
    for (int16_t i = 0; i < count && channel == 0; ++i) {
      if (WiFi.SSID(static_cast<uint8_t>(i)).equals(ssid)) channel = WiFi.channel(static_cast<uint8_t>(i));
    }
    WiFi.scanDelete();
    if (channel != 0) return channel;
  }
  return 0;
}

void startAp() {
  if (apActive) return;
  // Open AP is never allowed. Password comes from config (default 11111111).
  const AppConfig& cfg = Config::get();
  const char* pw = strlen(cfg.apPass) >= 8 ? cfg.apPass : "11111111";
  String ssid = String("ESP32-Setup-") + String((uint32_t)(ESP.getEfuseMac() & 0xFFFF), HEX);
  // AP+STA: the station keeps retrying in the background, so a router that comes back
  // later brings the device back online without a reboot.
  WiFi.mode(WIFI_AP_STA);
  uint8_t channel = lastStationChannel;
  if (channel == 0) channel = channelOfConfiguredNetwork(cfg);
  if (channel == 0) channel = 1;
  WiFi.softAP(ssid.c_str(), pw, channel);
  apActive = true;
  Serial.printf("AP mode: SSID %s, open http://192.168.4.1\n", ssid.c_str());
}

void stopAp() {
  if (!apActive) return;
  WiFi.softAPdisconnect(true);
  apActive = false;
  Serial.println("WiFi station connected; setup AP stopped.");
}

// TLS certificate checks need a valid clock. Plain MQTT and WS do not, so they start at once.
bool mqttNeedsClock() {
  const char* scheme = Config::ref().mqtt.scheme;
  return strcmp(scheme, "wss") == 0 || strcmp(scheme, "mqtts") == 0;
}

// Safe mode leaves the normal output setup out. Relays and fans still get their OFF level
// on pins that are on the board allow-list, so an unusable config cannot leave them floating.
void forceSafeOutputsOff(const AppConfig& cfg) {
  auto driveOff = [](int8_t gpio, bool activeHigh) {
    if (gpio < 0 || !GpioMap::isAllowed(gpio)) return;
    gpio_set_level(static_cast<gpio_num_t>(gpio), activeHigh ? 0 : 1);
    pinMode(gpio, OUTPUT);
  };
  for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
    if (cfg.relays[i].enabled) driveOff(cfg.relays[i].gpio, cfg.relays[i].activeHigh);
  }
  if (cfg.fan.enabled) {
    for (uint8_t i = 0; i < FAN_MAX_SPEEDS; ++i) driveOff(cfg.fan.speedGpio[i], cfg.fan.activeHigh);
  }
}

void startWifiTarget(WifiTarget target) {
  const AppConfig& cfg = Config::ref();
  if (target == WifiTarget::Primary && cfg.wifi.ssid[0] == '\0') {
    target = WifiTarget::Secondary;
  }
  const char* ssid = target == WifiTarget::Primary ? cfg.wifi.ssid : cfg.wifi.ssid2;
  const char* pass = target == WifiTarget::Primary ? cfg.wifi.pass : cfg.wifi.pass2;
  if (!ssid[0]) {
    wifiAttemptActive = false;
    startAp();
    wifiRetryAtMs = millis() + WIFI_RETRY_MS;
    return;
  }
  wifiTarget = target;
  stationOnline = false;
  net = NetState::Connecting;
  wifiAttemptActive = true;
  wifiAttemptStartedMs = millis();
  wifiRetryAtMs = 0;
  if (!apActive) WiFi.mode(WIFI_STA);
  else WiFi.mode(WIFI_AP_STA);
  // Cancel the previous attempt (radio and AP stay on) so the new one starts from a clean state.
  WiFi.disconnect(false);
  WiFi.begin(ssid, pass);
  Serial.printf("[wifi] connecting to %s network\n",
                target == WifiTarget::Primary ? "primary" : "backup");
}

void startWifi() {
  const AppConfig& cfg = Config::ref();
  WiFi.setHostname(cfg.hostname);
  WiFi.setAutoReconnect(false);
  WiFi.setSleep(false);
  if (cfg.wifi.ssid[0] == '\0' && cfg.wifi.ssid2[0] == '\0') {
    Serial.println("[wifi] no station credentials configured; starting setup AP");
    startAp();
    wifiRetryAtMs = millis() + WIFI_RETRY_MS;
    return;
  }
  WiFi.mode(WIFI_STA);
  startWifiTarget(cfg.wifi.ssid[0] ? WifiTarget::Primary : WifiTarget::Secondary);
}

bool primaryFoundInScan(int16_t count, const char* primarySsid) {
  for (int16_t i = 0; i < count; ++i) {
    if (WiFi.SSID(static_cast<uint8_t>(i)).equals(primarySsid)) return true;
  }
  return false;
}

void tickWifi() {
  const uint32_t nowMs = millis();
  const AppConfig& cfg = Config::ref();
  const char* targetSsid = wifiTarget == WifiTarget::Primary ? cfg.wifi.ssid : cfg.wifi.ssid2;
  // WiFi.SSID() returns a String (a heap allocation), so the match is re-read at most once a
  // second, or at once when the target changes.
  static const char* matchedFor = nullptr;
  static uint32_t matchCheckedMs = 0;
  static bool matchCached = false;
  bool connectedToTarget = false;
  if (WiFi.status() == WL_CONNECTED && targetSsid[0]) {
    if (matchedFor != targetSsid || nowMs - matchCheckedMs >= 1000UL) {
      matchCached = WiFi.SSID().equals(targetSsid);
      matchedFor = targetSsid;
      matchCheckedMs = nowMs;
    }
    connectedToTarget = matchCached;
  }

  if (connectedToTarget) {
    wifiAttemptActive = false;
    if (!stationOnline) {
      stationOnline = true;
      net = NetState::Online;
      stopAp();
      lastStationChannel = WiFi.channel();
      Serial.printf("[wifi] %s network connected, IP %s, channel %u\n",
                    wifiTarget == WifiTarget::Primary ? "primary" : "backup",
                    WiFi.localIP().toString().c_str(), (unsigned)lastStationChannel);
      if (!ntpStarted) {
        TimeService::startNtp();
        ntpStarted = true;
        timeWaitStartMs = nowMs;
      }
    }
    if (wifiTarget == WifiTarget::Secondary && cfg.wifi.ssid[0]) {
      if (primaryScanActive) {
        const int16_t result = WiFi.scanComplete();
        if (result == -1) return;
        primaryScanActive = false;
        if (result >= 0) {
          const bool found = primaryFoundInScan(result, cfg.wifi.ssid);
          WiFi.scanDelete();
          if (found) {
            Serial.println("[wifi] primary network detected; switching back to primary");
            startWifiTarget(WifiTarget::Primary);
            return;
          }
        }
        primaryScanAtMs = nowMs + WIFI_PRIMARY_SCAN_INTERVAL_MS;
      } else if (static_cast<int32_t>(nowMs - primaryScanAtMs) >= 0) {
        const int16_t result = WiFi.scanNetworks(true, true, false, 120, 0, cfg.wifi.ssid);
        primaryScanActive = result == -1;
        if (!primaryScanActive) {
          if (result >= 0 && primaryFoundInScan(result, cfg.wifi.ssid)) {
            WiFi.scanDelete();
            startWifiTarget(WifiTarget::Primary);
            return;
          }
          WiFi.scanDelete();
          primaryScanAtMs = nowMs + WIFI_PRIMARY_SCAN_INTERVAL_MS;
        }
      }
    }
    return;
  }

  if (stationOnline) {
    stationOnline = false;
    net = NetState::Connecting;
    primaryScanActive = false;
    WiFi.scanDelete();
    Serial.println("[wifi] station disconnected");
    if (!wifiAttemptActive) {
      startWifiTarget(cfg.wifi.ssid[0] ? WifiTarget::Primary : WifiTarget::Secondary);
      return;
    }
  }

  if (wifiAttemptActive && nowMs - wifiAttemptStartedMs >= WIFI_CONNECT_TIMEOUT_MS) {
    wifiAttemptActive = false;
    if (wifiTarget == WifiTarget::Primary && cfg.wifi.ssid2[0]) {
      Serial.println("[wifi] primary connection timed out; trying backup");
      startWifiTarget(WifiTarget::Secondary);
    } else {
      Serial.println("[wifi] station candidates unavailable; starting setup AP");
      startAp();
      wifiRetryAtMs = nowMs + WIFI_RETRY_MS;
    }
    return;
  }

  if (!wifiAttemptActive && static_cast<int32_t>(nowMs - wifiRetryAtMs) >= 0) {
    startWifiTarget(cfg.wifi.ssid[0] ? WifiTarget::Primary : WifiTarget::Secondary);
  }
}

void onRelayChange(uint8_t index, bool) {
  Mqtt::publishRelay(index, Relay::get(index));
}

void onFanChange(uint8_t) {
  Mqtt::publishFan(Fan::getSpeed());
}

void onSensor(float t, float h, bool hasH) {
  if (!sensorTelemetryQueue) {
    Mqtt::publishSensor(t, h, hasH);
    return;
  }
  SensorTelemetry latest;
  latest.temperature = t;
  latest.humidity = h;
  latest.hasHumidity = hasH;
  xQueueOverwrite(sensorTelemetryQueue, &latest);
}

void sensorAcquisitionTask(void*) {
  sensorTaskCore = static_cast<int8_t>(xPortGetCoreID());
  for (;;) {
    const uint32_t started = micros();
    Sensor::tick();
    const uint32_t elapsed = micros() - started;
    portENTER_CRITICAL(&sensorTaskMetricMux);
    if (elapsed > sensorTaskMaxUs) sensorTaskMaxUs = elapsed;
    sensorTaskTotalUs += elapsed;
    ++sensorTaskSamples;
    portEXIT_CRITICAL(&sensorTaskMetricMux);
    vTaskDelay(pdMS_TO_TICKS(SENSOR_TASK_PERIOD_MS));
  }
}

bool startSensorTask() {
  if (safeMode || !sensorTelemetryQueue) {
    Serial.println("[sensor-task] not started; safe mode or telemetry mailbox unavailable");
    return false;
  }
  const BaseType_t created = xTaskCreatePinnedToCore(
      sensorAcquisitionTask, "sensor_acq", SENSOR_TASK_STACK_BYTES, nullptr,
      SENSOR_TASK_PRIORITY, &sensorTaskHandle, SENSOR_TASK_CORE);
  if (created != pdPASS || !sensorTaskHandle) {
    sensorTaskHandle = nullptr;
    Serial.println("[sensor-task] creation failed; Sensor::tick() remains on loop task");
    return false;
  }
  Serial.printf("[sensor-task] started core=%d priority=%u stack=%u bytes period=%u ms\n",
                SENSOR_TASK_CORE, static_cast<unsigned>(SENSOR_TASK_PRIORITY),
                static_cast<unsigned>(SENSOR_TASK_STACK_BYTES),
                static_cast<unsigned>(SENSOR_TASK_PERIOD_MS));
  return true;
}

void flushSensorTelemetry() {
  if (!sensorTelemetryQueue) return;
  SensorTelemetry latest;
  if (xQueueReceive(sensorTelemetryQueue, &latest, 0) == pdTRUE) {
    Mqtt::publishSensor(latest.temperature, latest.humidity, latest.hasHumidity);
  }
}

void onClicks(uint8_t clicks) {
  Serial.printf("iTag clicks: %u\n", clicks);
  Fan::handleClicks(clicks);
}

void checkFactoryReset() {
  // hold BOOT (GPIO0, active LOW) for 5 seconds
  if (digitalRead(FACTORY_RESET_PIN) == LOW) {
    if (resetHoldStart == 0) resetHoldStart = millis();
    if (millis() - resetHoldStart >= FACTORY_RESET_HOLD_MS) {
      Serial.println("Factory reset: clearing config.");
      if (!Config::resetToDefaults()) {
        Serial.println("Factory reset failed; configuration was not changed.");
        resetHoldStart = 0;
        return;
      }
      delay(200);
      ESP.restart();
    }
  } else {
    resetHoldStart = 0;
  }
}

void tickNetwork() {
  tickWifi();
  TimeService::tick();

  if (net == NetState::Online && !mqttStarted) {
    const time_t now = time(nullptr);
    const bool clockValid = now > 1700000000;
    if (TimeService::ntpSynced() && !timeSynced) {
      timeSynced = true;
      Serial.println("[time] NTP synchronized; RTC updated when available");
      struct tm wall{};
      localtime_r(&now, &wall);
      Serial.printf("[time] device clock %04d-%02d-%02d %02d:%02d:%02d (epoch %ld)\n",
                    wall.tm_year + 1900, wall.tm_mon + 1, wall.tm_mday,
                    wall.tm_hour, wall.tm_min, wall.tm_sec, (long)now);
    }
    if (clockValid || !mqttNeedsClock()) {
      if (static_cast<int32_t>(millis() - mqttRetryAtMs) >= 0) {
        mqttStarted = Mqtt::begin();
        if (!mqttStarted) {
          mqttRetryAtMs = millis() + MQTT_RETRY_MS;
          Serial.printf("[mqtt] initialization retry scheduled in %u ms\n", MQTT_RETRY_MS);
        }
      }
    } else if (millis() - timeWaitStartMs > NTP_TIMEOUT_MS) {
      TimeService::startNtp();
      timeWaitStartMs = millis();
    }
  }
}
}  // namespace

void setup() {
  Ota::init();
  Serial.begin(115200);
  delay(200);
  Serial.println("\nESP32 Home Controller starting");
  logChipInfo();

  const esp_partition_t* runningPartition = esp_ota_get_running_partition();
  const char* filesystemLabel = runningPartition &&
      runningPartition->subtype == ESP_PARTITION_SUBTYPE_APP_OTA_1 ? "littlefs1" : "littlefs0";
  const bool filesystemReady = LittleFS.begin(false, "/littlefs", 10, filesystemLabel);
  if (!filesystemReady) {
    Serial.println("LittleFS mount failed; WebUI fallback page will be served.");
  }

  pinMode(FACTORY_RESET_PIN, INPUT_PULLUP);

  Config::begin();

  sensorTelemetryQueue = xQueueCreate(1, sizeof(SensorTelemetry));
  if (!sensorTelemetryQueue) {
    Serial.println("[sensor] telemetry mailbox allocation failed; using same-task MQTT callback");
  }

  // Safety: validate the GPIO map before touching any pin.
  // Setup-only snapshots live on the heap and are freed when setup() returns.
  std::unique_ptr<AppConfig> bootHolder(new (std::nothrow) AppConfig());
  std::unique_ptr<AppConfig> validationHolder(new (std::nothrow) AppConfig());
  if (!bootHolder || !validationHolder) {
    Serial.println("[boot] not enough memory for configuration snapshot; restarting");
    delay(2000);
    ESP.restart();
  }
  AppConfig& bootConfig = *bootHolder;
  AppConfig& validationConfig = *validationHolder;
  String err;
  std::vector<String> warnings;
  bootConfig = Config::get();

  // Validate each optional module by reusing one static scratch snapshot.
  // AppConfig contains all relay, sensor, OLED, and LED settings; keeping
  // several copies as setup() locals can exhaust the Arduino loop task stack.
  validationConfig = bootConfig;
  validationConfig.oled.enabled = false;
  validationConfig.ledClock.enabled = false;
  // Optional modules are validated independently so an absent or misconfigured
  // RTC cannot put otherwise-safe relay/fan outputs into safe mode.
  validationConfig.rtc.enabled = false;
  // The LED thermal sensor belongs to the optional LED module. It must not
  // make relay/fan core validation fail when LED Clock is disabled.
  validationConfig.ledThermalSensor.type = SensorType::None;
  validationConfig.ledThermalSensor.gpio = -1;
  if (!GpioMap::validate(validationConfig, err, warnings)) {
    Serial.printf("Core GPIO config invalid, running in safe mode: %s\n", err.c_str());
    safeMode = true;
  }

  if (!safeMode && bootConfig.oled.enabled) {
    validationConfig = bootConfig;
    validationConfig.ledClock.enabled = false;
    String oledError;
    std::vector<String> oledWarnings;
    if (!GpioMap::validate(validationConfig, oledError, oledWarnings)) {
      Serial.printf("[oled] invalid OLED GPIO configuration; disabling OLED only: %s\n",
                    oledError.c_str());
      bootConfig.oled.enabled = false;
    }
  }
  if (!safeMode && bootConfig.rtc.enabled && !bootConfig.oled.enabled) {
    validationConfig = bootConfig;
    validationConfig.ledClock.enabled = false;
    validationConfig.ledThermalSensor.type = SensorType::None;
    validationConfig.ledThermalSensor.gpio = -1;
    String rtcError;
    std::vector<String> rtcWarnings;
    if (!GpioMap::validate(validationConfig, rtcError, rtcWarnings)) {
      Serial.printf("[rtc] invalid RTC GPIO configuration; disabling RTC only: %s\n",
                    rtcError.c_str());
      bootConfig.rtc.enabled = false;
    }
  }
  if (!safeMode && bootConfig.ledClock.enabled) {
    validationConfig = bootConfig;
    String ledError;
    std::vector<String> ledWarnings;
    if (!GpioMap::validate(validationConfig, ledError, ledWarnings)) {
      Serial.printf("[led-clock] invalid LED GPIO configuration; disabling LED Clock only: %s\n",
                    ledError.c_str());
      bootConfig.ledClock.enabled = false;
    }
  }

  for (auto& w : warnings) Serial.printf("GPIO warning: %s\n", w.c_str());

  // Outputs go OFF before anything else. Relay::begin drives every relay to OFF first.
  if (safeMode) forceSafeOutputsOff(bootConfig);
  if (!safeMode) {
    Relay::begin();
    Fan::begin();
    Sensor::begin(bootConfig.ledClock.enabled);
    TemperatureFan::begin();
    Presence::begin();
    Schedule::begin();
    ITag::begin(onClicks);
  }

  // Initialize one I2C bus for the optional OLED and RTC. When OLED is active,
  // its configured pins are the shared bus; otherwise the RTC owns its WebUI pins.
  bool i2cBusReady = false;
  if (!safeMode && (bootConfig.oled.enabled || bootConfig.rtc.enabled)) {
    const int8_t sda = bootConfig.oled.enabled ? bootConfig.oled.sda : bootConfig.rtc.sda;
    const int8_t scl = bootConfig.oled.enabled ? bootConfig.oled.scl : bootConfig.rtc.scl;
    if (sda >= 0 && scl >= 0 && sda != scl) {
      i2cBusReady = Wire.begin(sda, scl, 100000);
      if (i2cBusReady) Wire.setClock(100000);
      else Serial.println("[i2c] bus initialization failed; RTC/OLED remain unavailable");
    }
  }

  if (!safeMode && bootConfig.oled.enabled && bootConfig.rtc.enabled &&
      (bootConfig.rtc.sda != bootConfig.oled.sda || bootConfig.rtc.scl != bootConfig.oled.scl)) {
    Serial.println("[i2c] RTC pins differ from OLED pins: the RTC uses the OLED bus and its own pins are ignored");
  }

  // Optional displays start only after core outputs and peripherals are safe.
  if (!safeMode && bootConfig.oled.enabled) {
    if (!i2cBusReady || !OledClock::begin(bootConfig.oled.driver, bootConfig.oled.sda,
                                         bootConfig.oled.scl, bootConfig.oled.address,
                                         bootConfig.oled.width, bootConfig.oled.height)) {
      Serial.println("[oled] initialization failed; continuing without OLED");
    }
  }
  TimeService::begin(safeMode ? RtcCfg{} : bootConfig.rtc, i2cBusReady);
  if (!safeMode) Alarm::begin();

  if (!safeMode && bootConfig.ledClock.enabled) {
    if (!LedClock::begin(bootConfig.ledClock)) {
      Serial.println("[led-clock] initialization failed; continuing without LED Clock");
    }
  }

  Relay::onChange(onRelayChange);
  Fan::onChange(onFanChange);
  Sensor::onReading(onSensor);
  sensorTaskRunning = startSensorTask();

  if (Config::get().pin[0] && strcmp(Config::get().pin, "123456") == 0) {
    Serial.println("WARNING: default WebUI PIN 123456 is still in use. Change it in Settings.");
  }

  startWifi();
  const bool webStarted = Web::begin(filesystemReady);
  if (!webStarted) {
    Serial.println("WebUI unavailable: startup synchronization failed.");
  } else {
    Serial.println("WebUI ready.");
  }

  otaVerificationPending = Ota::isPendingVerification();
  otaBootHealthy = filesystemReady && LittleFS.exists("/index.html") && webStarted &&
                   !Config::loadFailed() && !safeMode;
  otaVerificationAtMs = millis() + 15000;
  if (otaVerificationPending) {
    Serial.printf("[ota] pending image verification; startup check in 15 seconds (healthy=%d)\n",
                  otaBootHealthy ? 1 : 0);
  }
}

// Periodic health line: RSSI, free heap and largest free block (fragmentation).
// Helps tell weak signal apart from heap starvation when the WebUI or ping is slow.
static void logDiagnostics() {
  static uint32_t lastMs = 0;
  if (millis() - lastMs < 60000) return;
  lastMs = millis();
  const int rssi = WiFi.isConnected() ? WiFi.RSSI() : 0;
  // Lowest free stack ever seen (bytes) for the loop task and the AsyncTCP service task.
  // Use these to size the stacks from measurement instead of guessing.
  static TaskHandle_t asyncTask = nullptr;
  if (!asyncTask) asyncTask = xTaskGetHandle("async_tcp");
  const uint32_t loopStackFree = uxTaskGetStackHighWaterMark(nullptr) * sizeof(StackType_t);
  const uint32_t asyncStackFree = asyncTask ? uxTaskGetStackHighWaterMark(asyncTask) * sizeof(StackType_t) : 0;
  Serial.printf("[diag] rssi=%d heap=%u min=%u largest=%u mqtt=%d\n",
                rssi, ESP.getFreeHeap(), ESP.getMinFreeHeap(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT),
                Mqtt::connected() ? 1 : 0);
  const uint32_t sensorStackFree = sensorTaskHandle
      ? uxTaskGetStackHighWaterMark(sensorTaskHandle) * sizeof(StackType_t) : 0;
  Serial.printf("[diag] stack_free loop=%u async_tcp=%u sensor_task=%u loop_core=%d sensor_core=%d\n",
                (unsigned)loopStackFree, (unsigned)asyncStackFree,
                (unsigned)sensorStackFree, xPortGetCoreID(), (int)sensorTaskCore);
  uint32_t sensorMaxUs = 0, sensorSamples = 0;
  uint64_t sensorTotalUs = 0;
  portENTER_CRITICAL(&sensorTaskMetricMux);
  sensorMaxUs = sensorTaskMaxUs;
  sensorTotalUs = sensorTaskTotalUs;
  sensorSamples = sensorTaskSamples;
  sensorTaskMaxUs = 0;
  sensorTaskTotalUs = 0;
  sensorTaskSamples = 0;
  portEXIT_CRITICAL(&sensorTaskMetricMux);
  if (sensorSamples) {
    Serial.printf("[diag] sensor_task_tick avg_us=%u max_us=%u samples=%u\n",
                  (unsigned)(sensorTotalUs / sensorSamples),
                  (unsigned)sensorMaxUs, (unsigned)sensorSamples);
  }
  for (auto& metric : tickMetrics) {
    if (metric.samples) {
      Serial.printf("[diag] tick=%s avg_us=%u max_us=%u samples=%u\n",
                    metric.name, (unsigned)(metric.totalUs / metric.samples),
                    (unsigned)metric.maxUs, (unsigned)metric.samples);
    }
    metric.maxUs = 0;
    metric.totalUs = 0;
    metric.samples = 0;
  }
}

void loop() {
  measureTick(tickMetrics[0], [] { checkFactoryReset(); });
  measureTick(tickMetrics[1], [] { tickNetwork(); });
  logDiagnostics();
  measureTick(tickMetrics[2], [] { Mqtt::tick(); });

  if (!safeMode) {
    measureTick(tickMetrics[3], [] { Relay::tick(); });
    measureTick(tickMetrics[4], [] { Fan::tick(); });
    if (!sensorTaskRunning) measureTick(tickMetrics[5], [] { Sensor::tick(); });
    measureTick(tickMetrics[6], [] { ITag::tick(); });
    measureTick(tickMetrics[7], [] { TemperatureFan::tick(); });
    measureTick(tickMetrics[8], [] { Presence::tick(); });
    measureTick(tickMetrics[9], [] { Schedule::tick(); });
    measureTick(tickMetrics[10], [] { Alarm::tick(); });
  }
  measureTick(tickMetrics[11], [] { Web::tick(); });
  Ota::expireStalledUpload(millis());
  measureTick(tickMetrics[12], [] { OledClock::tick(); });
  measureTick(tickMetrics[13], [] { LedClock::tick(); });
  measureTick(tickMetrics[14], [] { flushSensorTelemetry(); });

  if (otaVerificationPending &&
      static_cast<int32_t>(millis() - otaVerificationAtMs) >= 0) {
    otaVerificationPending = false;
    if (otaBootHealthy && Ota::confirmRunningImage()) {
      Serial.println("[ota] new firmware confirmed; rollback protection cleared.");
    } else {
      Serial.println("[ota] startup validation failed; rolling back to previous firmware.");
      if (!Ota::rollbackRunningImage()) {
        // No previous image to return to: keep running this one and say so, rather than
        // pretending the rollback happened.
        Serial.println("[ota] rollback unavailable; staying on this firmware (no valid previous image).");
      }
    }
  }
  delay(5);
}
