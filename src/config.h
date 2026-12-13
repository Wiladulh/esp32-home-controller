#pragma once
#include <Arduino.h>

constexpr uint8_t MAX_RELAYS = 8;
constexpr uint8_t FAN_MAX_SPEEDS = 3;
constexpr size_t NAME_LEN = 32;
constexpr size_t HOST_LEN = 64;
constexpr size_t SECRET_LEN = 64;

// Sensor types supported in the GPIO map
enum class SensorType : uint8_t { None = 0, Dht22 = 1, Ds18b20 = 2, Dht11 = 3, Ntc = 4 };

struct RelayScheduleCfg {
  bool enabled = false;
  char on[6] = "18:00";
  char off[6] = "06:00";
};

struct HumanDetectorCfg {
  bool enabled = false;
  int8_t gpio = -1;
  uint16_t holdSec = 60;
};

struct RelayCfg {
  bool enabled = false;
  char name[NAME_LEN] = "";
  int8_t gpio = -1;
  int8_t buttonGpio = -1;    // optional momentary button
  bool activeHigh = true;
  RelayScheduleCfg schedule;
  HumanDetectorCfg humanDetector;
};

struct TemperatureFanCfg {
  bool enabled = false;
  bool speedEnabled[FAN_MAX_SPEEDS] = {false, false, false};
  float thresholdC[FAN_MAX_SPEEDS] = {0.0f, 0.0f, 0.0f};
  float hysteresisC = 3.0f;
};

struct FanCfg {
  bool enabled = false;
  char name[NAME_LEN] = "Fan 1";
  uint8_t maxSpeed = 3;      // 2 or 3
  int8_t speedGpio[FAN_MAX_SPEEDS] = {-1, -1, -1};  // speed 1..3 relay pins
  bool activeHigh = true;
  TemperatureFanCfg temperature;
};

struct SensorCfg {
  SensorType type = SensorType::None;
  int8_t gpio = -1;
  uint16_t intervalSec = 30;
  uint32_t ntcNominalOhms = 100000;
  uint32_t ntcSeriesOhms = 100000;
  float ntcBeta = 3950.0f;
  float ntcReferenceC = 25.0f;
};

using LedThermalSensorCfg = SensorCfg;

struct MqttCfg {
  char scheme[8] = "wss";    // wss (default, via Cloudflare), ws, mqtts, mqtt
  char host[HOST_LEN] = "";
  uint16_t port = 443;
  char path[HOST_LEN] = "/";
  char user[SECRET_LEN] = "";
  char pass[SECRET_LEN] = "";
  char topicPrefix[HOST_LEN] = "";  // e.g. "home1/"; empty = root
  bool enabled = true;
};

struct WifiCfg {
  char ssid[SECRET_LEN] = "";
  char pass[SECRET_LEN] = "";
};

enum class OledDriver : uint8_t { Ssd1306 = 0, Ssd1315 = 1, Sh1106 = 2 };

struct OledCfg {
  bool enabled = false;
  OledDriver driver = OledDriver::Ssd1315;
  int8_t sda = -1;
  int8_t scl = -1;
  uint8_t width = 128;
  uint8_t height = 64;
  uint8_t address = 0x3C;
};

enum class LedOrientation : uint8_t { Portrait = 0, Landscape = 1 };
enum class LedStartCorner : uint8_t { TopLeft = 0, TopRight = 1, BottomLeft = 2, BottomRight = 3 };
enum class LedWiringPattern : uint8_t { Serpentine = 0, Progressive = 1 };
enum class LedColorMode : uint8_t { Manual = 0, Automatic = 1, Weather = 2 };
enum class LedScheduleMode : uint8_t { AlwaysOn = 0, Scheduled = 1, AlwaysOff = 2 };
enum class LedWeatherStyle : uint8_t { Icon = 0, Numeric = 1, Both = 2 };

struct LedClockCfg {
  bool enabled = false;
  int8_t gpio = -1;
  uint8_t columns = 8;
  uint8_t rows = 15;
  LedOrientation orientation = LedOrientation::Portrait;
  LedStartCorner startCorner = LedStartCorner::TopLeft;
  LedWiringPattern wiringPattern = LedWiringPattern::Serpentine;
  bool reverseOrder = false;
  uint16_t clockDurationSec = 15;
  uint16_t dateDurationSec = 15;
  uint16_t weatherDurationSec = 15;
  bool weatherEnabled = false;
  LedWeatherStyle weatherStyle = LedWeatherStyle::Icon;
  float latitude = 0.0f;
  float longitude = 0.0f;
  uint16_t weatherRefreshSec = 3600;
  LedScheduleMode scheduleMode = LedScheduleMode::AlwaysOn;
  char scheduleStart[6] = "18:00";
  char scheduleEnd[6] = "06:00";
  LedColorMode colorMode = LedColorMode::Manual;
  uint32_t manualColor = 0xFFFFFF;
  uint8_t brightness = 50;  // manual brightness percentage (25..100)
  bool brightnessScheduleEnabled = false;
  char brightnessScheduleStart[6] = "22:00";
  char brightnessScheduleEnd[6] = "06:00";
  uint8_t scheduledBrightnessPercent = 50;
  bool thermalProtectionEnabled = false;
  uint16_t autoColorIntervalSec = 30;
  float coldBelowC = 18.0f;
  float coolBelowC = 23.0f;
  float hotAboveC = 30.0f;
  float veryHotAboveC = 35.0f;
  uint32_t colorVeryHot = 0xFF2400;
  uint32_t colorHot = 0xFF0000;
  uint32_t colorNormal = 0x00FF40;
  uint32_t colorCool = 0x00A5FF;
  uint32_t colorCold = 0x00FFFF;
  uint32_t colorRain = 0x0080FF;
  uint32_t colorStorm = 0xA000FF;
};

struct AppConfig {
  char pin[7] = "123456";    // WebUI PIN (default per user request)
  char hostname[NAME_LEN] = "esp32-home";
  char apPass[64] = "11111111";  // softAP password, 8..63 chars (default per user request)
  WifiCfg wifi;
  MqttCfg mqtt;
  RelayCfg relays[MAX_RELAYS];
  FanCfg fan;
  SensorCfg sensor;
  LedThermalSensorCfg ledThermalSensor;
  OledCfg oled;
  LedClockCfg ledClock;
  bool itagEnabled = false;
  char itagAddr[18] = "";    // "AA:BB:CC:DD:EE:FF"
  bool caEnabled = false;    // reserved: always false in v1 (bundle TLS by default)
};

namespace Config {
void begin();                          // load from NVS or defaults
AppConfig get();
// Read-only view of the current config without a copy. Only the loop task may use it:
// save() and resetToDefaults() also run there, so no writer can race with this reader.
// Other tasks (web, MQTT, BLE) must keep using get().
const AppConfig& ref();
bool save(const AppConfig& cfg);       // persists to NVS
bool resetToDefaults();                // true only after NVS keys are cleared
String toJson(bool includeSecrets);
bool fromJson(const char* json, AppConfig& out, String& err);
}
