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
// Dashboard changes are saved to NVS once no further change arrives for this long.
constexpr uint32_t AUTOSAVE_DELAY_MS = 10000UL;

std::unique_ptr<Adafruit_NeoPixel> pixels;
LedClockCfg activeCfg;
bool ready = false;
uint32_t lastFrameMs = 0;
int lastSecond = -1;
bool outputOff = false;
uint32_t appliedColor = 0;
uint32_t appliedDateColor = 0;
uint8_t appliedBrightness = 0;
uint8_t runtimeMode = 0;
uint32_t runtimeColor = 0xFFFFFF;
uint32_t runtimeDateColor = 0xFF9A00;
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
    // A missing/stale sensor blocks output, but does not create a false over-temperature latch.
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

uint8_t percentToNeoPixelBrightness(uint8_t percent) {
  return LedClockLogic::brightnessPercentToRaw(percent);
}

uint8_t targetBrightnessPercent() {
  uint8_t manual;
  portENTER_CRITICAL(&controlMux);
  manual = runtimeBrightness;
  portEXIT_CRITICAL(&controlMux);
  return brightnessScheduleAllows() ? activeCfg.scheduledBrightnessPercent : manual;
}

// Time color (dateLine = false) or date color (dateLine = true). Both follow the same mode.
uint32_t currentColor(bool dateLine) {
  uint8_t mode;
  uint32_t manualTime;
  uint32_t manualDate;
  portENTER_CRITICAL(&controlMux);
  mode = runtimeMode;
  manualTime = runtimeColor;
  manualDate = runtimeDateColor;
  portEXIT_CRITICAL(&controlMux);

  if (mode == static_cast<uint8_t>(LedColorMode::Automatic)) {
    const uint32_t intervalSec = activeCfg.autoColorIntervalSec > 0 ? activeCfg.autoColorIntervalSec : 1U;
    const uint32_t interval = intervalSec * 1000UL;
    uint8_t index = static_cast<uint8_t>((millis() / interval) % LedClockLogic::AUTO_PALETTE_SIZE);
    if (dateLine) index = LedClockLogic::dateColorPaletteIndex(index);
    return LedClockLogic::AUTO_PALETTE[index];
  }
  return dateLine ? manualDate : manualTime;
}

void setPixel(int x, int y, uint32_t color) {
  if (!pixels) return;
  const bool landscape = activeCfg.orientation == LedOrientation::Landscape;
  const int index = LedClockLogic::pixelIndex(
      activeCfg.columns, activeCfg.rows, x, y, landscape,
      static_cast<uint8_t>(activeCfg.startCorner),
      static_cast<uint8_t>(activeCfg.wiringPattern), activeCfg.reverseOrder);
  if (index >= 0 && index < pixels->numPixels()) pixels->setPixelColor(index, color);
}

void clearPixels() {
  if (!pixels) return;
  pixels->clear();
}

void fillBlock(int x0, int y0, int width, int height, uint32_t color) {
  for (int y = y0; y < y0 + height; ++y) {
    for (int x = x0; x < x0 + width; ++x) setPixel(x, y, color);
  }
}

const uint8_t DIGITS[10][5] = {
  {0x07,0x05,0x05,0x05,0x07}, {0x02,0x06,0x02,0x02,0x07},
  {0x07,0x01,0x07,0x04,0x07}, {0x07,0x01,0x07,0x01,0x07},
  {0x05,0x05,0x07,0x01,0x01}, {0x07,0x04,0x07,0x01,0x07},
  {0x07,0x04,0x07,0x05,0x07}, {0x07,0x01,0x02,0x02,0x02},
  {0x07,0x05,0x07,0x05,0x07}, {0x07,0x05,0x07,0x01,0x07}
};

void drawDigit(int x, int y, int value, uint32_t color) {
  if (value < 0 || value > 9) return;
  for (int row = 0; row < 5; ++row) {
    for (int col = 0; col < 3; ++col) {
      if (DIGITS[value][row] & (1U << (2 - col))) setPixel(x + col, y + row, color);
    }
  }
}

// Two digits side by side: 3 + 1 + 3 = 7 columns, which fits one 8-column panel.
void drawPairAt(int x, int y, int value, uint32_t color) {
  drawDigit(x, y, (value / 10) % 10, color);
  drawDigit(x + 4, y, value % 10, color);
}

// 5x7 digit, bit 4 = leftmost column. Only lit pixels are written.
void drawGlyph5x7(int x, int y, int value, uint32_t color) {
  if (value < 0 || value > 9) return;
  for (int row = 0; row < LedClockLogic::BIG_GLYPH_H; ++row) {
    const uint8_t bits = LedClockLogic::GLYPH_4X7[value][row];
    for (int col = 0; col < LedClockLogic::BIG_GLYPH_W; ++col) {
      if (bits & (1U << (LedClockLogic::BIG_GLYPH_W - 1 - col))) setPixel(x + col, y + row, color);
    }
  }
}

// Portrait: HH, MM, then the date as a lit block with dark digits (panel 3).
// Landscape: HH:MM in 5x7 digits across the full 24-column width; no date.
void drawNumericPage(const tm& local, uint32_t timeColor, uint32_t dateColor) {
  const bool landscape = activeCfg.orientation == LedOrientation::Landscape;
  clearPixels();
  const int values[2] = {local.tm_hour, local.tm_min};
  if (landscape) {
    drawGlyph5x7(LedClockLogic::BIG_X_H1, 0, (values[0] / 10) % 10, timeColor);
    drawGlyph5x7(LedClockLogic::BIG_X_H2, 0, values[0] % 10, timeColor);
    for (uint8_t row : LedClockLogic::BIG_COLON_ROWS) setPixel(LedClockLogic::BIG_COLON_X, row, timeColor);
    drawGlyph5x7(LedClockLogic::BIG_X_M1, 0, (values[1] / 10) % 10, timeColor);
    drawGlyph5x7(LedClockLogic::BIG_X_M2, 0, values[1] % 10, timeColor);
    (void)dateColor;
    return;
  }
  for (int i = 0; i < 2; ++i) {
    drawPairAt(0, LedClockLogic::stackedLineY(static_cast<uint8_t>(i)), values[i], timeColor);
  }
  const int top = LedClockLogic::stackedLineY(LedClockLogic::DATE_LINE);
  fillBlock(0, top, LedClockLogic::PANEL_SIZE, LedClockLogic::PANEL_SIZE, dateColor);
  drawPairAt(0, top, local.tm_mday, 0);
}


// Writes the runtime color and brightness to NVS once the dashboard has been quiet for
// AUTOSAVE_DELAY_MS. Runs on the loop task, which owns Config::save(); it does not restart.
void persistIfDue() {
  bool due;
  portENTER_CRITICAL(&controlMux);
  due = settingsDirty && millis() - settingsChangedMs >= AUTOSAVE_DELAY_MS;
  portEXIT_CRITICAL(&controlMux);
  if (!due) return;

  // Static: AppConfig is too large to copy onto the loop task stack.
  static AppConfig next;
  next = Config::ref();
  portENTER_CRITICAL(&controlMux);
  next.ledClock.colorMode = static_cast<LedColorMode>(runtimeMode);
  next.ledClock.manualColor = runtimeColor;
  next.ledClock.manualDateColor = runtimeDateColor;
  next.ledClock.brightness = runtimeBrightness;
  portEXIT_CRITICAL(&controlMux);

  const bool saved = Config::save(next);
  portENTER_CRITICAL(&controlMux);
  if (saved) settingsDirty = false;
  else settingsChangedMs = millis();  // retry after another delay
  portEXIT_CRITICAL(&controlMux);
  Serial.printf("[led-clock] settings autosave %s\n", saved ? "saved" : "failed");
}

void render() {
  if (!pixels) return;
  updateThermalProtection();
  const uint32_t timeColor = currentColor(false);
  const uint32_t dateColor = currentColor(true);
  const bool thermalOutputAllowed = !activeCfg.thermalProtectionEnabled ||
                                    (!isThermalCutoffLatched() && thermalSensorReadyInternal());
  const uint8_t brightnessPercent = thermalOutputAllowed ? targetBrightnessPercent() : 0;
  const uint8_t brightnessValue = brightnessPercent == 0 ? 0 : percentToNeoPixelBrightness(brightnessPercent);
  pixels->setBrightness(brightnessValue);
  if (!thermalOutputAllowed) {
    pixels->clear();
    pixels->show();
    appliedColor = timeColor;
    appliedDateColor = dateColor;
    appliedBrightness = 0;
    lastFrameMs = millis();
    return;
  }
  const time_t now = time(nullptr);
  tm local{};
  const bool synced = now >= 1700000000 && localtime_r(&now, &local);
  if (synced) {
    drawNumericPage(local, timeColor, dateColor);
  } else {
    clearPixels();
  }
  pixels->show();
  appliedColor = timeColor;
  appliedDateColor = dateColor;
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
  // The matrix is fixed to three 8x8 panels, whatever the stored size says.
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
  runtimeDateColor = fixed.manualDateColor;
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
  pixels->setBrightness(percentToNeoPixelBrightness(runtimeBrightness));
  pixels->clear();
  pixels->show();

  ready = true;
  outputOff = false;
  lastSecond = -1;
  render();

  Serial.printf("[led-clock] ready: %u x %u = %u LEDs, GPIO %d, manual brightness %u%%\n",
                fixed.columns, fixed.rows, count, fixed.gpio, runtimeBrightness);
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
  const uint32_t timeColor = currentColor(false);
  const uint32_t dateColor = currentColor(true);
  const uint8_t brightnessValue = effectiveBrightness();
  const bool colorChanged = timeColor != appliedColor || dateColor != appliedDateColor;
  const bool brightnessChanged = brightnessValue != appliedBrightness;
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

uint32_t manualDateColor() {
  uint32_t value;
  portENTER_CRITICAL(&controlMux);
  value = runtimeDateColor;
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

bool setDashboardControls(int mode, uint32_t color, uint32_t dateColor, int brightnessValue,
                          bool hasMode, bool hasColor, bool hasDateColor, bool hasBrightness,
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
  if (hasDateColor && dateColor > 0xFFFFFFUL) {
    error = "dateColor must be a 24-bit RGB value";
    return false;
  }
  if (hasBrightness && (brightnessValue < MIN_BRIGHTNESS_PERCENT || brightnessValue > MAX_BRIGHTNESS_PERCENT)) {
    error = "brightness must be 3 to 100 percent";
    return false;
  }
  portENTER_CRITICAL(&controlMux);
  if (hasMode) runtimeMode = static_cast<uint8_t>(mode);
  if (hasColor) runtimeColor = color;
  if (hasDateColor) runtimeDateColor = dateColor;
  if (hasBrightness) runtimeBrightness = static_cast<uint8_t>(brightnessValue);
  settingsDirty = true;
  settingsChangedMs = millis();
  portEXIT_CRITICAL(&controlMux);
  return true;
}

}  // namespace LedClock
