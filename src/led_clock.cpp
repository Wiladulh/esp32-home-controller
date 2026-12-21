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

constexpr uint8_t MIN_BRIGHTNESS_PERCENT = 25;
constexpr uint8_t MAX_BRIGHTNESS_PERCENT = 100;
constexpr uint32_t THERMAL_RESET_HOLD_MS = 30000UL;

std::unique_ptr<Adafruit_NeoPixel> pixels;
LedClockCfg activeCfg;
bool ready = false;
uint32_t lastFrameMs = 0;
uint32_t pageStartedMs = 0;
int lastSecond = -1;
int lastPage = -1;
uint32_t appliedColor = 0;
uint8_t appliedBrightness = 0;
uint8_t runtimeMode = 0;
uint32_t runtimeColor = 0xFFFFFF;
uint8_t runtimeBrightness = 50;
bool thermalCutoffLatched = false;
uint32_t thermalCoolSinceMs = 0;
portMUX_TYPE thermalMux = portMUX_INITIALIZER_UNLOCKED;
portMUX_TYPE controlMux = portMUX_INITIALIZER_UNLOCKED;

enum class Page : uint8_t { Clock, Date };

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

uint32_t currentColor() {
  LedColorMode mode;
  uint32_t manual;
  portENTER_CRITICAL(&controlMux);
  mode = static_cast<LedColorMode>(runtimeMode);
  manual = runtimeColor;
  portEXIT_CRITICAL(&controlMux);

  if (mode == LedColorMode::Manual) return manual;
  if (mode == LedColorMode::Automatic) {
    static const uint32_t palette[] = {
      0xFF2020, 0xFF9A00, 0xD8FF00, 0x00E070, 0x008CFF, 0xB000FF
    };
    const uint32_t intervalSec = activeCfg.autoColorIntervalSec > 0 ? activeCfg.autoColorIntervalSec : 1U;
    const uint32_t interval = intervalSec * 1000UL;
    return palette[(millis() / interval) % (sizeof(palette) / sizeof(palette[0]))];
  }
  return manual;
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

void drawCompactDigit(int x, int y, int value, uint32_t color) {
  if (value < 0 || value > 9) return;
  for (int row = 0; row < LedClockLogic::DIGIT_HEIGHT; ++row) {
    const uint8_t glyph = LedClockLogic::digitGlyph(static_cast<uint8_t>(value), row);
    for (int col = 0; col < LedClockLogic::DIGIT_WIDTH; ++col) {
      if (glyph & (1U << (LedClockLogic::DIGIT_WIDTH - 1 - col))) {
        setPixel(x + col, y + row, color);
      }
    }
  }
}

void drawLandscapeClockDigit(int x, int value, uint32_t color) {
  if (value < 0 || value > 9) return;
  for (int row = 0; row < LedClockLogic::CLOCK_DIGIT_HEIGHT; ++row) {
    const uint8_t glyph = LedClockLogic::clockDigitGlyph(static_cast<uint8_t>(value), row);
    for (int col = 0; col < LedClockLogic::CLOCK_DIGIT_WIDTH; ++col) {
      if (glyph & (1U << (LedClockLogic::CLOCK_DIGIT_WIDTH - 1 - col))) {
        setPixel(x + col, row, color);
      }
    }
  }
}

void drawLandscapeClockPage(const tm& local, uint32_t color) {
  const int digits[4] = {
    local.tm_hour / 10, local.tm_hour % 10,
    local.tm_min / 10, local.tm_min % 10
  };
  clearPixels();
  for (uint8_t i = 0; i < 4; ++i) {
    drawLandscapeClockDigit(LedClockLogic::clockDigitX(i), digits[i], color);
  }
  if (LedClockLogic::clockColonVisible(local.tm_sec)) {
    setPixel(LedClockLogic::CLOCK_COLON_X, 2, color);
    setPixel(LedClockLogic::CLOCK_COLON_X, 5, color);
  }
}

void drawLandscapeDatePage(const tm& local, uint32_t color) {
  static constexpr int digitX[6] = {0, 3, 9, 12, 18, 21};
  static constexpr int slashX[2] = {6, 15};
  static constexpr uint8_t slashGlyph[LedClockLogic::DIGIT_HEIGHT] = {
    0b001, 0b001, 0b010, 0b100, 0b100
  };
  const int year = (local.tm_year + 1900) % 100;
  const int digits[6] = {
    local.tm_mday / 10, local.tm_mday % 10,
    (local.tm_mon + 1) / 10, (local.tm_mon + 1) % 10,
    year / 10, year % 10
  };
  clearPixels();
  for (uint8_t i = 0; i < 6; ++i) {
    drawCompactDigit(digitX[i], 1, digits[i], color);
  }
  for (uint8_t slash = 0; slash < 2; ++slash) {
    for (int row = 0; row < LedClockLogic::DIGIT_HEIGHT; ++row) {
      for (int col = 0; col < LedClockLogic::DIGIT_WIDTH; ++col) {
        if (slashGlyph[row] & (1U << (LedClockLogic::DIGIT_WIDTH - 1 - col))) {
          setPixel(slashX[slash] + col, 1 + row, color);
        }
      }
    }
  }
}

void drawPair(int y, int value, uint32_t color, int logicalWidth) {
  const int tens = (value / 10) % 10;
  const int ones = value % 10;
  const int x = LedClockLogic::centeredPairX(logicalWidth);
  if (x >= 0) {
    drawCompactDigit(x, y, tens, color);
    drawCompactDigit(x + LedClockLogic::DIGIT_WIDTH + LedClockLogic::DIGIT_PAIR_GAP,
                     y, ones, color);
  } else {
    const int digitX = (logicalWidth - LedClockLogic::DIGIT_WIDTH) / 2;
    drawCompactDigit(digitX, y, (millis() / 2000U & 1U) ? ones : tens, color);
  }
}

void drawNumericPage(const tm& local, bool datePage, uint32_t color) {
  const bool landscape = activeCfg.orientation == LedOrientation::Landscape;
  const int width = landscape ? activeCfg.rows : activeCfg.columns;
  const int height = landscape ? activeCfg.columns : activeCfg.rows;

  if (landscape && LedClockLogic::landscapeClockFits(width, height)) {
    if (datePage) drawLandscapeDatePage(local, color);
    else drawLandscapeClockPage(local, color);
    return;
  }

  const int values[3] = {
    datePage ? local.tm_mday : local.tm_hour,
    datePage ? local.tm_mon + 1 : local.tm_min,
    datePage ? (local.tm_year + 1900) % 100 : local.tm_sec
  };
  clearPixels();
  if (height >= 15) {
    for (int i = 0; i < 3; ++i) drawPair(i * 5, values[i], color, width);
  } else if (height >= 5) {
    const int slot = static_cast<int>((millis() / 2000U) % 3U);
    drawPair((height - LedClockLogic::DIGIT_HEIGHT) / 2, values[slot], color, width);
  } else {
    const int digit = static_cast<int>((millis() / 2000U) % 6U);
    const int value = values[digit / 2];
    drawCompactDigit((width - LedClockLogic::DIGIT_WIDTH) / 2, 0,
                     digit & 1 ? value % 10 : value / 10, color);
  }
}

uint32_t pageDuration(Page page) {
  if (page == Page::Clock) return static_cast<uint32_t>(activeCfg.clockDurationSec) * 1000UL;
  return static_cast<uint32_t>(activeCfg.dateDurationSec) * 1000UL;
}

Page nextPage(Page page) {
  if (page == Page::Clock) return Page::Date;
  return Page::Clock;
}

Page currentPage = Page::Clock;

void render() {
  if (!pixels) return;
  updateThermalProtection();
  const uint32_t color = currentColor();
  const bool thermalOutputAllowed = !activeCfg.thermalProtectionEnabled ||
                                    (!isThermalCutoffLatched() && thermalSensorReadyInternal());
  const uint8_t brightnessPercent = thermalOutputAllowed ? targetBrightnessPercent() : 0;
  const uint8_t brightnessValue = brightnessPercent == 0 ? 0 : percentToNeoPixelBrightness(brightnessPercent);
  pixels->setBrightness(brightnessValue);
  if (!thermalOutputAllowed) {
    pixels->clear();
    pixels->show();
    appliedColor = color;
    appliedBrightness = 0;
    lastFrameMs = millis();
    return;
  }
  const time_t now = time(nullptr);
  tm local{};
  const bool synced = now >= 1700000000 && localtime_r(&now, &local);
  if (synced) {
    drawNumericPage(local, currentPage == Page::Date, color);
  } else {
    clearPixels();
  }
  pixels->show();
  appliedColor = color;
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
  const uint16_t count = static_cast<uint16_t>(cfg.columns) * cfg.rows;
  if (cfg.gpio < 0 || !GpioMap::isAllowed(cfg.gpio) ||
      !LedClockLogic::validDimensions(cfg.columns, cfg.rows) || count > LedClockLogic::MAX_LED_COUNT) {
    Serial.println("[led-clock] invalid GPIO or matrix dimensions; module disabled");
    return false;
  }
  activeCfg = cfg;
  runtimeMode = static_cast<uint8_t>(cfg.colorMode);
  runtimeColor = cfg.manualColor;
  runtimeBrightness = cfg.brightness < MIN_BRIGHTNESS_PERCENT ? MIN_BRIGHTNESS_PERCENT :
                      (cfg.brightness > MAX_BRIGHTNESS_PERCENT ? MAX_BRIGHTNESS_PERCENT : cfg.brightness);
  setThermalCutoffLatched(false);
  thermalCoolSinceMs = 0;

  pixels.reset(new (std::nothrow) Adafruit_NeoPixel(
      count, static_cast<uint8_t>(cfg.gpio), NEO_GRB + NEO_KHZ800));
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
  currentPage = Page::Clock;
  pageStartedMs = millis();
  lastSecond = -1;
  lastPage = -1;
  render();

  Serial.printf("[led-clock] ready: %u x %u = %u LEDs, GPIO %d, manual brightness %u%%\n",
                cfg.columns, cfg.rows, count, cfg.gpio, runtimeBrightness);
  return true;
}

void tick() {
  if (!ready || !pixels) return;
  updateThermalProtection();
  if (!scheduleAllows(activeCfg)) {
    if (lastPage != -2) {
      pixels->clear();
      pixels->show();
      lastPage = -2;
    }
    return;
  }
  if (lastPage == -2) {
    currentPage = Page::Clock;
    pageStartedMs = millis();
    lastPage = -1;
  }

  const uint32_t nowMs = millis();
  if (nowMs - pageStartedMs >= pageDuration(currentPage)) {
    currentPage = nextPage(currentPage);
    pageStartedMs = nowMs;
    lastPage = -1;
  }

  const time_t now = time(nullptr);
  tm local{};
  const int second = now >= 1700000000 && localtime_r(&now, &local) ? local.tm_sec : -1;
  const uint32_t color = currentColor();
  const uint8_t brightnessValue = effectiveBrightness();
  const bool colorChanged = color != appliedColor;
  const bool brightnessChanged = brightnessValue != appliedBrightness;
  const bool pageChanged = static_cast<int>(currentPage) != lastPage;
  if (pageChanged || second != lastSecond || colorChanged || brightnessChanged ||
      nowMs - lastFrameMs >= 1000U) {
    render();
    lastSecond = second;
    lastPage = static_cast<int>(currentPage);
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
    error = "brightness must be 25 to 100 percent";
    return false;
  }
  portENTER_CRITICAL(&controlMux);
  if (hasMode) runtimeMode = static_cast<uint8_t>(mode);
  if (hasColor) runtimeColor = color;
  if (hasBrightness) runtimeBrightness = static_cast<uint8_t>(brightnessValue);
  portEXIT_CRITICAL(&controlMux);
  return true;
}

}  // namespace LedClock
