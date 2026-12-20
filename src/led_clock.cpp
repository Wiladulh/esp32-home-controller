#include "led_clock.h"
#include "gpio_map.h"
#include "led_clock_logic.h"
#include "sensor.h"

#include <Adafruit_NeoPixel.h>
#include <esp_heap_caps.h>
#include <memory>
#include <new>
#include <time.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

constexpr uint8_t MIN_BRIGHTNESS_PERCENT = 3;
constexpr uint8_t MAX_BRIGHTNESS_PERCENT = 100;
constexpr uint32_t THERMAL_RESET_HOLD_MS = 30000UL;
constexpr uint32_t AUTOSAVE_DELAY_MS = 10000UL;
constexpr uint32_t COLON_COLOR = 0xFF0000;

std::unique_ptr<Adafruit_NeoPixel> pixels;
LedClockCfg activeCfg;
bool ready = false;
uint32_t lastFrameMs = 0;
int lastSecond = -1;
bool outputOff = false;
uint32_t appliedColor = 0;
uint8_t appliedBrightness = 0;
uint8_t runtimeMode = 0;
uint32_t runtimeColor = 0xFFFFFF;
uint8_t runtimeBrightness = 50;
bool settingsDirty = false;
uint32_t settingsChangedMs = 0;
bool thermalCutoffLatched = false;
uint32_t thermalCoolSinceMs = 0;
portMUX_TYPE thermalMux = portMUX_INITIALIZER_UNLOCKED;
portMUX_TYPE controlMux = portMUX_INITIALIZER_UNLOCKED;

bool parseTime(const char* value, int& minutes) {
  if (!value || strlen(value) != 5 || value[2] != ':') return false;
  if (value[0] < '0' || value[0] > '2' || value[1] < '0' || value[1] > '9' ||
      value[3] < '0' || value[3] > '5' || value[4] < '0' || value[4] > '9') return false;
  const int hour = (value[0] - '0') * 10 + value[1] - '0';
  if (hour >= 24) return false;
  minutes = hour * 60 + (value[3] - '0') * 10 + value[4] - '0';
  return true;
}

bool timeRangeAllows(const char* startValue, const char* endValue) {
  time_t now = time(nullptr);
  if (now < 1700000000) return false;
  tm local{};
  if (!localtime_r(&now, &local)) return false;
  int start = 0, end = 0;
  if (!parseTime(startValue, start) || !parseTime(endValue, end)) return false;
  return LedClockLogic::scheduleAllows(local.tm_hour * 60 + local.tm_min, start, end);
}

bool scheduleAllows(const LedClockCfg& cfg) {
  if (cfg.scheduleMode == LedScheduleMode::AlwaysOn) return true;
  if (cfg.scheduleMode == LedScheduleMode::AlwaysOff) return false;
  return timeRangeAllows(cfg.scheduleStart, cfg.scheduleEnd);
}

bool brightnessScheduleAllows() {
  return activeCfg.brightnessScheduleEnabled &&
         timeRangeAllows(activeCfg.brightnessScheduleStart, activeCfg.brightnessScheduleEnd);
}

bool isThermalCutoffLatched() {
  bool value;
  portENTER_CRITICAL(&thermalMux);
  value = thermalCutoffLatched;
  portEXIT_CRITICAL(&thermalMux);
  return value;
}

void setThermalCutoffLatched(bool value) {
  portENTER_CRITICAL(&thermalMux);
  thermalCutoffLatched = value;
  portEXIT_CRITICAL(&thermalMux);
}

bool thermalSensorReadyInternal() {
  const SensorType sensorType = Sensor::ledThermalType();
  if ((sensorType != SensorType::Ds18b20 && sensorType != SensorType::Ntc) ||
      !Sensor::ledThermalIsFresh()) return false;
  const float temperature = Sensor::ledThermalTemperature();
  return isfinite(temperature) &&
         (sensorType == SensorType::Ntc ? (temperature >= -40.0f && temperature <= 150.0f)
                                        : (temperature >= -55.0f && temperature <= 125.0f));
}

void updateThermalProtection() {
  if (!activeCfg.thermalProtectionEnabled) {
    setThermalCutoffLatched(false);
    thermalCoolSinceMs = 0;
    return;
  }
  if (!thermalSensorReadyInternal()) {
    thermalCoolSinceMs = 0;
    return;
  }
  const float temperature = Sensor::ledThermalTemperature();
  if (LedClockLogic::thermalCutoffReached(temperature)) {
    setThermalCutoffLatched(true);
    thermalCoolSinceMs = 0;
    return;
  }
  if (!isThermalCutoffLatched()) return;
  if (LedClockLogic::thermalResetEligible(temperature)) {
    if (thermalCoolSinceMs == 0) thermalCoolSinceMs = millis();
    else if (millis() - thermalCoolSinceMs >= THERMAL_RESET_HOLD_MS) {
      setThermalCutoffLatched(false);
      thermalCoolSinceMs = 0;
    }
  } else {
    thermalCoolSinceMs = 0;
  }
}

uint8_t targetBrightnessPercent() {
  uint8_t manual;
  portENTER_CRITICAL(&controlMux);
  manual = runtimeBrightness;
  portEXIT_CRITICAL(&controlMux);
  return brightnessScheduleAllows() ? activeCfg.scheduledBrightnessPercent : manual;
}

uint32_t currentColor() {
  uint8_t mode;
  uint32_t manual;
  portENTER_CRITICAL(&controlMux);
  mode = runtimeMode;
  manual = runtimeColor;
  portEXIT_CRITICAL(&controlMux);

  if (mode == static_cast<uint8_t>(LedColorMode::Automatic)) {
    const uint32_t intervalSec = activeCfg.autoColorIntervalSec > 0 ? activeCfg.autoColorIntervalSec : 1U;
    const uint32_t interval = intervalSec * 1000UL;
    const uint8_t index = static_cast<uint8_t>((millis() / interval) % LedClockLogic::AUTO_PALETTE_SIZE);
    return LedClockLogic::AUTO_PALETTE[index];
  }
  return manual;
}

void setPixel(int x, int y, uint32_t color) {
  if (!pixels) return;
  const int index = LedClockLogic::pixelIndex(
      activeCfg.columns, activeCfg.rows, x, y, true,
      static_cast<uint8_t>(activeCfg.startCorner),
      static_cast<uint8_t>(activeCfg.wiringPattern), activeCfg.reverseOrder);
  if (index >= 0 && index < pixels->numPixels()) pixels->setPixelColor(index, color);
}

void clearPixels() {
  if (!pixels) return;
  pixels->clear();
}

void drawDigit(uint8_t style, int x, int y, int value, uint32_t color) {
  if (value < 0 || value > 9) return;
  const int width = LedClockLogic::glyphWidth(style);
  const int height = LedClockLogic::glyphHeight(style);
  for (int row = 0; row < height; ++row) {
    for (int col = 0; col < width; ++col) {
      if (LedClockLogic::digitPixel(style, static_cast<uint8_t>(value), row, col)) {
        setPixel(x + col, y + row, color);
      }
    }
  }
}

void drawClock(const tm& local, uint32_t timeColor) {
  clearPixels();
  const uint8_t style = activeCfg.digitStyle < LedClockLogic::DIGIT_STYLE_COUNT
                            ? activeCfg.digitStyle
                            : static_cast<uint8_t>(LedClockLogic::DIGIT_STANDARD);

  int y = LedClockLogic::BIG_Y;
  int xH1 = LedClockLogic::BIG_X_H1;
  int xH2 = LedClockLogic::BIG_X_H2;
  int xM1 = LedClockLogic::BIG_X_M1;
  int xM2 = LedClockLogic::BIG_X_M2;
  int xColon = LedClockLogic::BIG_COLON_X;
  const uint8_t* colonRows = LedClockLogic::BIG_COLON_ROWS;

  if (style == LedClockLogic::DIGIT_SMALL) {
    y = LedClockLogic::SMALL_Y;
    xH1 = LedClockLogic::SMALL_X_H1;
    xH2 = LedClockLogic::SMALL_X_H2;
    xM1 = LedClockLogic::SMALL_X_M1;
    xM2 = LedClockLogic::SMALL_X_M2;
    xColon = LedClockLogic::SMALL_COLON_X;
    colonRows = LedClockLogic::SMALL_COLON_ROWS;
  } else if (style == LedClockLogic::DIGIT_COMPACT_4X7) {
    y = LedClockLogic::MED_Y;
    xH1 = LedClockLogic::MED_X_H1;
    xH2 = LedClockLogic::MED_X_H2;
    xM1 = LedClockLogic::MED_X_M1;
    xM2 = LedClockLogic::MED_X_M2;
    xColon = LedClockLogic::MED_COLON_X;
    colonRows = LedClockLogic::MED_COLON_ROWS;
  }

  drawDigit(style, xH1, y, (local.tm_hour / 10) % 10, timeColor);
  drawDigit(style, xH2, y, local.tm_hour % 10, timeColor);
  if (local.tm_sec % 2 == 0) {
    for (int i = 0; i < 2; ++i) setPixel(xColon, colonRows[i], COLON_COLOR);
  }
  drawDigit(style, xM1, y, (local.tm_min / 10) % 10, timeColor);
  drawDigit(style, xM2, y, local.tm_min % 10, timeColor);
}

void persistIfDue() {
  bool due;
  portENTER_CRITICAL(&controlMux);
  due = settingsDirty && millis() - settingsChangedMs >= AUTOSAVE_DELAY_MS;
  portEXIT_CRITICAL(&controlMux);
  if (!due) return;

  static AppConfig next;
  next = Config::ref();
  portENTER_CRITICAL(&controlMux);
  next.ledClock.colorMode = static_cast<LedColorMode>(runtimeMode);
  next.ledClock.manualColor = runtimeColor;
  next.ledClock.brightness = runtimeBrightness;
  portEXIT_CRITICAL(&controlMux);

  const bool saved = Config::save(next);
  portENTER_CRITICAL(&controlMux);
  if (saved) settingsDirty = false;
  else settingsChangedMs = millis();
  portEXIT_CRITICAL(&controlMux);
  Serial.printf("[led-clock] settings autosave %s\n", saved ? "saved" : "failed");
}

void render() {
  if (!pixels) return;
  updateThermalProtection();
  const uint32_t timeColor = currentColor();
  const bool thermalOutputAllowed = !activeCfg.thermalProtectionEnabled ||
                                    (!isThermalCutoffLatched() && thermalSensorReadyInternal());
  const uint8_t brightnessPercent = thermalOutputAllowed ? targetBrightnessPercent() : 0;
  const uint8_t brightnessValue = brightnessPercent == 0 ? 0 : LedClockLogic::brightnessPercentToRaw(brightnessPercent);
  pixels->setBrightness(brightnessValue);
  if (!thermalOutputAllowed) {
    pixels->clear();
    pixels->show();
    appliedColor = timeColor;
    appliedBrightness = 0;
    lastFrameMs = millis();
    return;
  }
  const time_t now = time(nullptr);
  tm local{};
  const bool synced = now >= 1700000000 && localtime_r(&now, &local);
  if (synced) {
    drawClock(local, timeColor);
  } else {
    clearPixels();
  }
  pixels->show();
  appliedColor = timeColor;
  appliedBrightness = brightnessPercent;
  lastFrameMs = millis();
}

}  // namespace

namespace LedClock {

bool begin(const LedClockCfg& cfg) {
  if (!cfg.enabled) {
    ready = false;
    pixels.reset();
    Serial.println("[led-clock] disabled; no LED buffer allocated");
    return true;
  }
  LedClockCfg fixed = cfg;
  fixed.columns = LedClockLogic::MATRIX_COLUMNS;
  fixed.rows = LedClockLogic::MATRIX_ROWS;
  const uint16_t count = static_cast<uint16_t>(fixed.columns) * fixed.rows;
  if (fixed.gpio < 0 || !GpioMap::isAllowed(fixed.gpio) ||
      !LedClockLogic::validDimensions(fixed.columns, fixed.rows) || count > LedClockLogic::MAX_LED_COUNT) {
    Serial.println("[led-clock] invalid GPIO or matrix dimensions; module disabled");
    return false;
  }
  activeCfg = fixed;
  portENTER_CRITICAL(&controlMux);
  runtimeMode = static_cast<uint8_t>(fixed.colorMode);
  runtimeColor = fixed.manualColor;
  runtimeBrightness = fixed.brightness < MIN_BRIGHTNESS_PERCENT ? MIN_BRIGHTNESS_PERCENT :
                      (fixed.brightness > MAX_BRIGHTNESS_PERCENT ? MAX_BRIGHTNESS_PERCENT : fixed.brightness);
  settingsDirty = false;
  portEXIT_CRITICAL(&controlMux);
  setThermalCutoffLatched(false);
  thermalCoolSinceMs = 0;

  pixels.reset(new (std::nothrow) Adafruit_NeoPixel(
      count, static_cast<uint8_t>(fixed.gpio), NEO_GRB + NEO_KHZ800));
  if (!pixels) {
    Serial.println("[led-clock] allocation failed");
    return false;
  }
  Serial.printf("[led-clock] heap before begin=%u largest=%u\n", (unsigned)ESP.getFreeHeap(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  pixels->begin();
  Serial.printf("[led-clock] heap after begin=%u largest=%u\n", (unsigned)ESP.getFreeHeap(),
                (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT));
  if (!pixels->getPixels()) {
    Serial.println("[led-clock] NeoPixel framebuffer allocation failed");
    pixels.reset();
    return false;
  }
  pixels->setBrightness(LedClockLogic::brightnessPercentToRaw(runtimeBrightness));
  pixels->clear();
  pixels->show();

  ready = true;
  outputOff = false;
  lastSecond = -1;
  render();

  Serial.printf("[led-clock] ready: landscape %u x %u = %u LEDs, GPIO %d, manual brightness %u%%\n",
                fixed.rows, fixed.columns, count, fixed.gpio, runtimeBrightness);
  return true;
}

void tick() {
  if (!ready || !pixels) return;
  updateThermalProtection();
  persistIfDue();
  if (!scheduleAllows(activeCfg)) {
    if (!outputOff) {
      pixels->clear();
      pixels->show();
      outputOff = true;
    }
    return;
  }
  outputOff = false;

  const uint32_t nowMs = millis();
  const time_t now = time(nullptr);
  tm local{};
  const int second = now >= 1700000000 && localtime_r(&now, &local) ? local.tm_sec : -1;
  const uint32_t timeColor = currentColor();
  const uint8_t brightnessPercent = effectiveBrightness();
  const bool colorChanged = timeColor != appliedColor;
  const bool brightnessChanged = brightnessPercent != appliedBrightness;
  if (second != lastSecond || colorChanged || brightnessChanged || nowMs - lastFrameMs >= 1000U) {
    render();
    lastSecond = second;
  }
}

bool enabled() { return ready; }

uint8_t colorMode() {
  uint8_t value;
  portENTER_CRITICAL(&controlMux);
  value = runtimeMode;
  portEXIT_CRITICAL(&controlMux);
  return value;
}

uint32_t manualColor() {
  uint32_t value;
  portENTER_CRITICAL(&controlMux);
  value = runtimeColor;
  portEXIT_CRITICAL(&controlMux);
  return value;
}

uint8_t brightness() {
  uint8_t value;
  portENTER_CRITICAL(&controlMux);
  value = runtimeBrightness;
  portEXIT_CRITICAL(&controlMux);
  return value;
}

uint8_t effectiveBrightness() {
  if (activeCfg.thermalProtectionEnabled &&
      (isThermalCutoffLatched() || !thermalSensorReadyInternal())) return 0;
  return targetBrightnessPercent();
}

bool thermalProtectionEnabled() { return ready && activeCfg.thermalProtectionEnabled; }
bool thermalSensorReady() { return thermalProtectionEnabled() && thermalSensorReadyInternal(); }
bool thermalTripped() {
  return thermalProtectionEnabled() && (isThermalCutoffLatched() || !thermalSensorReadyInternal());
}
float thermalTemperature() { return Sensor::ledThermalTemperature(); }

bool setDashboardControls(int mode, uint32_t color, int brightnessValue,
                          bool hasMode, bool hasColor, bool hasBrightness,
                          String& error) {
  if (!ready) {
    error = "LED Clock is disabled";
    return false;
  }
  if (hasMode && (mode < 0 || mode > 1)) {
    error = "color mode must be 0 or 1";
    return false;
  }
  if (hasColor && color > 0xFFFFFFUL) {
    error = "color must be a 24-bit RGB value";
    return false;
  }
  if (hasBrightness && (brightnessValue < MIN_BRIGHTNESS_PERCENT || brightnessValue > MAX_BRIGHTNESS_PERCENT)) {
    error = "brightness must be 3 to 100 percent";
    return false;
  }
  portENTER_CRITICAL(&controlMux);
  if (hasMode) runtimeMode = static_cast<uint8_t>(mode);
  if (hasColor) runtimeColor = color;
  if (hasBrightness) runtimeBrightness = static_cast<uint8_t>(brightnessValue);
  settingsDirty = true;
  settingsChangedMs = millis();
  portEXIT_CRITICAL(&controlMux);
  return true;
}

}  // namespace LedClock