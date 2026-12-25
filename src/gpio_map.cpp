#include "gpio_map.h"
#include "led_clock_logic.h"
#include <cstring>
#include <utility>

namespace {
#if defined(HC_BOARD_ESP8266)
// NodeMCU / ESP-12F. GPIO 6-11 are flash and are not listed. GPIO 0, 2 and 15 are boot-strapping
// pins; they are allowed only for uses that tolerate the level at reset (e.g. a touch button).
constexpr int8_t BOARD_PINS[] = {0, 1, 2, 3, 4, 5, 12, 13, 14, 15, 16};
constexpr const char* BOARD_NAME = "NodeMCU ESP-12F (ESP8266)";
#else
constexpr int8_t BOARD_PINS[] = {4, 16, 17, 18, 19, 21, 22, 23, 25, 26, 27, 32, 33};
constexpr const char* BOARD_NAME = "Wemos D1 mini ESP32";
#endif
constexpr size_t BOARD_PIN_COUNT = sizeof(BOARD_PINS) / sizeof(BOARD_PINS[0]);

// The ESP8266 has one ADC (A0, 0-1 V, not a GPIO), so no GPIO can be an NTC input there.
bool isAdc1Pin(int8_t gpio) {
#if defined(HC_BOARD_ESP8266)
  (void)gpio;
  return false;
#else
  return gpio == 32 || gpio == 33;
#endif
}

bool onBoard(int8_t gpio) {
  for (size_t i = 0; i < BOARD_PIN_COUNT; i++) if (BOARD_PINS[i] == gpio) return true;
  return false;
}
bool reservedForPsram(int8_t gpio) {
#if defined(HC_BOARD_ESP8266)
  (void)gpio;
  return false;  // no PSRAM on the ESP8266
#else
  return psramFound() && (gpio == 16 || gpio == 17);
#endif
}
bool claim(std::vector<std::pair<int8_t, String>>& used, int8_t gpio, const String& who,
           String& err, bool shareInput = false) {
  if (!GpioMap::isAllowed(gpio)) {
    if (reservedForPsram(gpio)) {
      err = who + ": GPIO " + String((int)gpio) + " is reserved for PSRAM on this board";
      return false;
    }
    err = who + ": GPIO " + String((int)gpio) + " is not available on this board";
    return false;
  }
  for (const auto& item : used) {
    if (item.first != gpio) continue;
    if (shareInput && item.second == "PIR input") return true;
    err = who + ": GPIO " + String((int)gpio) + " conflicts with " + item.second;
    return false;
  }
  used.push_back({gpio, who});
  return true;
}
bool validTime(const char* value) {
  if (strlen(value) != 5 || value[2] != ':') return false;
  if (value[0] < '0' || value[0] > '2' || value[1] < '0' || value[1] > '9' ||
      value[3] < '0' || value[3] > '5' || value[4] < '0' || value[4] > '9') return false;
  const int hour = (value[0] - '0') * 10 + value[1] - '0';
  return hour < 24;
}
}

namespace GpioMap {
const char* boardName() { return BOARD_NAME; }
size_t allowedCount() {
  size_t count = 0;
  for (size_t i = 0; i < BOARD_PIN_COUNT; ++i) {
    if (isAllowed(BOARD_PINS[i])) ++count;
  }
  return count;
}
int8_t allowedPin(size_t index) {
  size_t availableIndex = 0;
  for (size_t i = 0; i < BOARD_PIN_COUNT; ++i) {
    if (!isAllowed(BOARD_PINS[i])) continue;
    if (availableIndex++ == index) return BOARD_PINS[i];
  }
  return -1;
}
bool isAllowed(int8_t gpio) { return onBoard(gpio) && !reservedForPsram(gpio); }

bool validate(const AppConfig& cfg, String& err, std::vector<String>& warnings) {
  warnings.clear();
  std::vector<std::pair<int8_t, String>> used;
  for (uint8_t i = 0; i < MAX_RELAYS; i++) {
    const RelayCfg& r = cfg.relays[i];
    if (!r.enabled) continue;
    const String label = "Relay " + String(i + 1);
    if (r.gpio < 0) { err = label + ": output GPIO is not set"; return false; }
    if (!claim(used, r.gpio, label + " output", err)) return false;
    if (r.buttonGpio >= 0 && !claim(used, r.buttonGpio, label + " button", err)) return false;
    if (r.schedule.enabled && (!validTime(r.schedule.on) || !validTime(r.schedule.off) ||
                               strcmp(r.schedule.on, r.schedule.off) == 0)) {
      err = label + ": schedule requires valid, different HH:MM times";
      return false;
    }
    if (r.humanDetector.enabled) {
      if (r.humanDetector.gpio < 0) { err = label + ": PIR GPIO is not set"; return false; }
      if (!claim(used, r.humanDetector.gpio, "PIR input", err, true)) return false;
      if (r.humanDetector.holdSec < 1 || r.humanDetector.holdSec > 3600) {
        err = label + ": PIR hold time must be 1..3600 seconds";
        return false;
      }
    }
  }
#if !defined(HC_NO_FAN)
  if (cfg.fan.enabled) {
    if (cfg.fan.maxSpeed != 2 && cfg.fan.maxSpeed != 3) {
      err = "Fan: max speed must be 2 or 3"; return false;
    }
    for (uint8_t s = 0; s < cfg.fan.maxSpeed; s++) {
      if (cfg.fan.speedGpio[s] < 0) {
        err = "Fan speed " + String(s + 1) + ": GPIO is not set";
        return false;
      }
      if (!claim(used, cfg.fan.speedGpio[s], "Fan speed " + String(s + 1), err)) return false;
    }
  }
#endif
  if (cfg.sensor.type != SensorType::None) {
    if (cfg.sensor.gpio < 0) { err = "Room sensor: GPIO is not set"; return false; }
    if (cfg.sensor.type == SensorType::Ntc && !isAdc1Pin(cfg.sensor.gpio)) {
      err = "Room NTC sensor requires an ADC1 GPIO (GPIO32 or GPIO33); ADC2 is unavailable with Wi-Fi";
      return false;
    }
    if (!claim(used, cfg.sensor.gpio, "Room sensor", err)) return false;
  }
  if (cfg.ledClock.enabled && cfg.ledThermalSensor.type != SensorType::None) {
    if (cfg.ledThermalSensor.gpio < 0) { err = "LED thermal sensor: GPIO is not set"; return false; }
    if (cfg.ledThermalSensor.type == SensorType::Ntc && !isAdc1Pin(cfg.ledThermalSensor.gpio)) {
      err = "LED NTC sensor requires an ADC1 GPIO (GPIO32 or GPIO33); ADC2 is unavailable with Wi-Fi";
      return false;
    }
    const bool samePhysicalSensor = cfg.ledThermalSensor.type == cfg.sensor.type &&
                                    cfg.ledThermalSensor.gpio == cfg.sensor.gpio;
    if (!samePhysicalSensor &&
        !claim(used, cfg.ledThermalSensor.gpio, "LED thermal sensor", err)) return false;
  }
  if (cfg.oled.enabled) {
    if (cfg.oled.sda < 0 || cfg.oled.scl < 0 || cfg.oled.sda == cfg.oled.scl) {
      err = "OLED: SDA and SCL must be two different GPIOs";
      return false;
    }
    if (!claim(used, cfg.oled.sda, "OLED I2C SDA", err) ||
        !claim(used, cfg.oled.scl, "OLED I2C SCL", err)) return false;
  }
  if (cfg.ledClock.enabled) {
    if (cfg.ledClock.gpio < 0 || !LedClockLogic::validDimensions(
            cfg.ledClock.columns, cfg.ledClock.rows)) {
      err = "LED Clock: data GPIO and usable matrix dimensions are required (minimum 3x5, maximum 256 LEDs)";
      return false;
    }
    if (!claim(used, cfg.ledClock.gpio, "WS2812B data", err)) return false;
  }
  return true;
}

}