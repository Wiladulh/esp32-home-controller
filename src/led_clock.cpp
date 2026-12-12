#include "led_clock.h"
#include "gpio_map.h"
#include "led_clock_logic.h"
#include "sensor.h"

#include <Adafruit_NeoPixel.h>
#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <esp_crt_bundle.h>
#include <WiFi.h>
#include <memory>
#include <new>
#include <time.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace {

class BuiltinCaBundleClient final : public NetworkClientSecure {
 public:
  void useBuiltinCaBundle() {
    sslclient->bundle_attach_cb = &esp_crt_bundle_attach;
    _use_ca_bundle = true;
    _use_insecure = false;
  }
};
constexpr uint32_t WEATHER_MAX_RESPONSE = 4096;
constexpr uint32_t WEATHER_RETRY_MIN_MS = 300000;
constexpr uint32_t WEATHER_STALE_AFTER_MS = 6UL * 60UL * 60UL * 1000UL;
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

enum class Page : uint8_t { Clock, Date, Weather };

struct WeatherSnapshot {
  bool valid = false;
  int todayCode = -1;
  int tomorrowCode = -1;
  float todayMax = 0.0f;
  float tomorrowMax = 0.0f;
  uint32_t updatedAtMs = 0;
};
WeatherSnapshot weather;
portMUX_TYPE weatherMux = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t weatherTaskHandle = nullptr;

uint32_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (static_cast<uint32_t>(r) << 16) |
         (static_cast<uint32_t>(g) << 8) | b;
}

uint8_t red(uint32_t c) { return static_cast<uint8_t>((c >> 16) & 0xFF); }
uint8_t green(uint32_t c) { return static_cast<uint8_t>((c >> 8) & 0xFF); }
uint8_t blue(uint32_t c) { return static_cast<uint8_t>(c & 0xFF); }

WeatherSnapshot weatherCopy() {
  WeatherSnapshot copy;
  portENTER_CRITICAL(&weatherMux);
  copy = weather;
  portEXIT_CRITICAL(&weatherMux);
  if (copy.valid && static_cast<uint32_t>(millis() - copy.updatedAtMs) > WEATHER_STALE_AFTER_MS) {
    copy.valid = false;
  }
  return copy;
}

bool fetchWeather(const LedClockCfg& cfg, WeatherSnapshot& result) {
  if (WiFi.status() != WL_CONNECTED || time(nullptr) < 1700000000) return false;
  char url[256];
  const int n = snprintf(url, sizeof(url),
      "https://api.open-meteo.com/v1/forecast?latitude=%.5f&longitude=%.5f"
      "&daily=weather_code,temperature_2m_max&forecast_days=2&timezone=auto",
      cfg.latitude, cfg.longitude);
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(url)) return false;

  BuiltinCaBundleClient tlsClient;
  tlsClient.setHandshakeTimeout(5);
  tlsClient.useBuiltinCaBundle();

  HTTPClient http;
  http.setConnectTimeout(3500);
  http.setTimeout(4500);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  if (!http.begin(tlsClient, String(url))) return false;

  const int status = http.GET();
  if (status != HTTP_CODE_OK) {
    http.end();
    return false;
  }
  const int responseLength = http.getSize();
  if (responseLength <= 0 || static_cast<uint32_t>(responseLength) > WEATHER_MAX_RESPONSE) {
    http.end();
    return false;
  }
  String body = http.getString();
  http.end();
  if (body.length() == 0 || body.length() > WEATHER_MAX_RESPONSE) return false;

  JsonDocument doc;
  const DeserializationError parseError =
      deserializeJson(doc, body, DeserializationOption::NestingLimit(8));
  if (parseError) return false;
  JsonArrayConst codes = doc["daily"]["weather_code"].as<JsonArrayConst>();
  JsonArrayConst maxima = doc["daily"]["temperature_2m_max"].as<JsonArrayConst>();
  if (codes.size() < 2 || maxima.size() < 2 ||
      !codes[0].is<int>() || !codes[1].is<int>() ||
      !maxima[0].is<float>() || !maxima[1].is<float>()) return false;

  const float today = maxima[0].as<float>();
  const float tomorrow = maxima[1].as<float>();
  if (!isfinite(today) || !isfinite(tomorrow) ||
      today < -90.0f || today > 70.0f ||
      tomorrow < -90.0f || tomorrow > 70.0f) return false;

  result.valid = true;
  result.todayCode = codes[0].as<int>();
  result.tomorrowCode = codes[1].as<int>();
  result.todayMax = today;
  result.tomorrowMax = tomorrow;
  result.updatedAtMs = millis();
  return true;
}

bool scheduleAllows(const LedClockCfg& cfg);

void weatherTask(void*) {
  uint32_t nextAttempt = 0;
  for (;;) {
    const LedClockCfg cfg = Config::get().ledClock;
    if (cfg.enabled && cfg.weatherEnabled && scheduleAllows(cfg) &&
        WiFi.status() == WL_CONNECTED &&
        static_cast<int32_t>(millis() - nextAttempt) >= 0) {
      WeatherSnapshot fresh;
      if (fetchWeather(cfg, fresh)) {
        portENTER_CRITICAL(&weatherMux);
        weather = fresh;
        portEXIT_CRITICAL(&weatherMux);
        nextAttempt = millis() + static_cast<uint32_t>(cfg.weatherRefreshSec) * 1000UL;
        Serial.printf("[led-clock] weather updated: code=%d/%d, max=%.1f/%.1f C\n",
                      fresh.todayCode, fresh.tomorrowCode, fresh.todayMax, fresh.tomorrowMax);
      } else {
        nextAttempt = millis() + WEATHER_RETRY_MIN_MS;
        Serial.println("[led-clock] weather refresh failed; retaining last-known data");
      }
    }
    vTaskDelay(pdMS_TO_TICKS(5000));
  }
}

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
  if ((sensorType != SensorType::Ds18b20 && sensorType != SensorType::Ntc100k) ||
      !Sensor::ledThermalIsFresh()) return false;
  const float temperature = Sensor::ledThermalTemperature();
  return isfinite(temperature) &&
         (sensorType == SensorType::Ntc100k ? (temperature >= -40.0f && temperature <= 150.0f)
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
    const uint32_t interval = static_cast<uint32_t>(activeCfg.autoColorIntervalSec) * 1000UL;
    return palette[(millis() / interval) % (sizeof(palette) / sizeof(palette[0]))];
  }

  const WeatherSnapshot w = weatherCopy();
  if (!w.valid) return activeCfg.colorNormal;
  if (w.todayCode >= 95) return activeCfg.colorStorm;
  if ((w.todayCode >= 71 && w.todayCode <= 77) || w.todayCode == 85 || w.todayCode == 86)
    return activeCfg.colorCold;
  if ((w.todayCode >= 51 && w.todayCode <= 67) ||
      (w.todayCode >= 80 && w.todayCode <= 82)) return activeCfg.colorRain;
  if (w.todayMax >= activeCfg.veryHotAboveC) return activeCfg.colorVeryHot;
  if (w.todayMax >= activeCfg.hotAboveC) return activeCfg.colorHot;
  if (w.todayMax < activeCfg.coldBelowC) return activeCfg.colorCold;
  if (w.todayMax < activeCfg.coolBelowC) return activeCfg.colorCool;
  return activeCfg.colorNormal;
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

void drawPair(int y, int value, uint32_t color, int logicalWidth) {
  const int tens = (value / 10) % 10;
  const int ones = value % 10;
  if (logicalWidth >= 7) {
    const int x = (logicalWidth - 7) / 2;
    drawDigit(x, y, tens, color);
    drawDigit(x + 4, y, ones, color);
  } else {
    const int x = (logicalWidth - 3) / 2;
    drawDigit(x, y, (millis() / 1000U & 1U) ? ones : tens, color);
  }
}

void drawMinus(int x, int y, uint32_t color) {
  for (int col = 0; col < 3; ++col) setPixel(x + col, y + 2, color);
}

void drawWeatherTemperature(int y, int value, uint32_t color, int logicalWidth) {
  value = value < -99 ? -99 : (value > 99 ? 99 : value);
  if (value >= 0) {
    drawPair(y, value, color, logicalWidth);
    return;
  }

  const int magnitude = -value;
  const int tens = magnitude / 10;
  const int ones = magnitude % 10;
  if (logicalWidth >= 11) {
    const int x = (logicalWidth - 11) / 2;
    drawMinus(x, y, color);
    drawDigit(x + 4, y, tens, color);
    drawDigit(x + 8, y, ones, color);
    return;
  }

  const int x = (logicalWidth - 3) / 2;
  const uint8_t frame = static_cast<uint8_t>((millis() / 1000U) % 3U);
  if (frame == 0) drawMinus(x, y, color);
  else drawDigit(x, y, frame == 1 ? tens : ones, color);
}

void drawNumericPage(const tm& local, bool datePage, uint32_t color) {
  const bool landscape = activeCfg.orientation == LedOrientation::Landscape;
  const int width = landscape ? activeCfg.rows : activeCfg.columns;
  const int height = landscape ? activeCfg.columns : activeCfg.rows;
  const int values[3] = {
    datePage ? local.tm_mday : local.tm_hour,
    datePage ? local.tm_mon + 1 : local.tm_min,
    datePage ? (local.tm_year + 1900) % 100 : local.tm_sec
  };
  clearPixels();
  if (height >= 15) {
    for (int i = 0; i < 3; ++i) drawPair(i * 5, values[i], color, width);
  } else if (height >= 5) {
    const int slot = static_cast<int>((millis() / 1000U) % 3U);
    drawPair((height - 5) / 2, values[slot], color, width);
  } else {
    const int digit = static_cast<int>((millis() / 1000U) % 6U);
    const int value = values[digit / 2];
    drawDigit((width - 3) / 2, 0, digit & 1 ? value % 10 : value / 10, color);
  }
}

void drawWeatherIcon(int x, int y, int w, int h, int code, uint32_t color) {
  const uint32_t dim = rgb(red(color) / 3, green(color) / 3, blue(color) / 3);
  if (code == 0 || code == 1) {
    const int cx = x + w / 2;
    const int cy = y + h / 2;
    for (int i = -2; i <= 2; ++i) {
      setPixel(cx + i, cy, color);
      if (h > 4) setPixel(cx, cy + i, color);
    }
    setPixel(cx - 1, cy - 1, color);
    setPixel(cx + 1, cy + 1, color);
    return;
  }
  for (int i = 0; i < w; ++i) {
    const int yy = y + h / 2 + ((i % 3) == 0 ? -1 : 0);
    setPixel(x + i, yy, dim);
  }
  if (code >= 95) {
    setPixel(x + w / 2, y + h / 2 + 1, color);
    setPixel(x + w / 2 - 1, y + h / 2 + 2, color);
    setPixel(x + w / 2, y + h / 2 + 2, color);
  } else if ((code >= 71 && code <= 77) || code == 85 || code == 86) {
    const int cx = x + w / 2;
    const int cy = y + h / 2;
    setPixel(cx, cy, color);
    setPixel(cx - 1, cy - 1, color);
    setPixel(cx + 1, cy - 1, color);
    setPixel(cx - 1, cy + 1, color);
    setPixel(cx + 1, cy + 1, color);
  } else if ((code >= 51 && code <= 67) || (code >= 80 && code <= 82)) {
    for (int i = 1; i < w; i += 3) {
      setPixel(x + i, y + h / 2 + 1, color);
      setPixel(x + i - 1, y + h / 2 + 2, color);
    }
  } else {
    setPixel(x + 1, y + h / 2 - 1, dim);
    setPixel(x + w - 2, y + h / 2 - 1, dim);
  }
}

void drawWeatherPage(uint32_t color) {
  const WeatherSnapshot w = weatherCopy();
  const bool landscape = activeCfg.orientation == LedOrientation::Landscape;
  const int width = landscape ? activeCfg.rows : activeCfg.columns;
  const int height = landscape ? activeCfg.columns : activeCfg.rows;
  clearPixels();
  if (!w.valid) {
    if (width >= 3 && height >= 5) {
      drawDigit((width - 3) / 2, (height - 5) / 2, 0, color);
      setPixel(width / 2, height / 2, color);
    }
    return;
  }

  // "Icons + temperature" alternates complete frames so the two layers never overlap.
  const bool showIcons = activeCfg.weatherStyle != LedWeatherStyle::Numeric &&
      (activeCfg.weatherStyle != LedWeatherStyle::Both || ((millis() / 2000U) % 2U) == 0U);
  const bool showTemps = activeCfg.weatherStyle != LedWeatherStyle::Icon && !showIcons;

  if (!landscape) {
    const int panelHeight = height / 2;
    if (showIcons) {
      drawWeatherIcon(0, 0, width, panelHeight, w.todayCode, color);
      drawWeatherIcon(0, panelHeight, width, height - panelHeight, w.tomorrowCode, color);
    }
    if (showTemps && panelHeight >= 5) {
      drawWeatherTemperature((panelHeight - 5) / 2,
          static_cast<int>(lroundf(w.todayMax)), color, width);
      drawWeatherTemperature(panelHeight + (height - panelHeight - 5) / 2,
          static_cast<int>(lroundf(w.tomorrowMax)), color, width);
    }
  } else {
    const int panelWidth = width / 2;
    if (showIcons) {
      drawWeatherIcon(0, 0, panelWidth, height, w.todayCode, color);
      drawWeatherIcon(panelWidth, 0, width - panelWidth, height, w.tomorrowCode, color);
    }
    if (showTemps && height >= 5) {
      drawWeatherTemperature((height - 5) / 2,
          static_cast<int>(lroundf(w.todayMax)), color, panelWidth);
      drawWeatherTemperature((height - 5) / 2,
          static_cast<int>(lroundf(w.tomorrowMax)), color, width - panelWidth);
    }
  }
}

uint32_t pageDuration(Page page) {
  if (page == Page::Clock) return static_cast<uint32_t>(activeCfg.clockDurationSec) * 1000UL;
  if (page == Page::Date) return static_cast<uint32_t>(activeCfg.dateDurationSec) * 1000UL;
  return static_cast<uint32_t>(activeCfg.weatherDurationSec) * 1000UL;
}

Page nextPage(Page page) {
  if (page == Page::Clock) return Page::Date;
  if (page == Page::Date) return activeCfg.weatherEnabled ? Page::Weather : Page::Clock;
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
  if (currentPage == Page::Weather) {
    drawWeatherPage(color);
  } else if (synced) {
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
  pixels->begin();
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

  if (cfg.weatherEnabled && !weatherTaskHandle) {
    const BaseType_t created = xTaskCreatePinnedToCore(
        weatherTask, "led-weather", 6144, nullptr, 1, &weatherTaskHandle, 0);
    if (created != pdPASS) {
      weatherTaskHandle = nullptr;
      Serial.println("[led-clock] weather task creation failed");
    }
  }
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
  if (hasMode && (mode < 0 || mode > 2)) {
    error = "color mode must be 0, 1 or 2";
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
