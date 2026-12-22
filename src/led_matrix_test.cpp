#include <Arduino.h>
#include <Adafruit_NeoPixel.h>

namespace {
constexpr uint8_t DATA_PIN = 27;
constexpr uint16_t LED_COUNT = 192;
constexpr uint8_t BRIGHTNESS = 20;  // 7.8% of full scale
constexpr uint16_t CHASE_STEP_MS = 350;
constexpr uint32_t MODULE_VIEW_MS = 8000;
constexpr uint32_t MARKER_VIEW_MS = 2500;

Adafruit_NeoPixel strip(LED_COUNT, DATA_PIN, NEO_GRB + NEO_KHZ800);

void clearStrip() {
  strip.clear();
  strip.show();
}

void fillRange(uint16_t first, uint16_t count, uint32_t color) {
  for (uint16_t i = first; i < first + count; ++i) {
    strip.setPixelColor(i, color);
  }
}

void showModuleOrder() {
  strip.clear();
  fillRange(0, 64, strip.Color(255, 0, 0));
  fillRange(64, 64, strip.Color(0, 255, 0));
  fillRange(128, 64, strip.Color(0, 0, 255));
  strip.show();
  delay(MODULE_VIEW_MS);
  clearStrip();
  delay(1000);
}

void showIndexMarker(uint16_t index, uint32_t color) {
  strip.clear();
  strip.setPixelColor(index, color);
  strip.show();
  delay(MARKER_VIEW_MS);
}

void showChainEndpoints() {
  showIndexMarker(0, strip.Color(0, 255, 0));
  showIndexMarker(63, strip.Color(255, 0, 0));
  showIndexMarker(64, strip.Color(0, 255, 0));
  showIndexMarker(127, strip.Color(255, 0, 0));
  showIndexMarker(128, strip.Color(0, 255, 0));
  showIndexMarker(191, strip.Color(255, 0, 0));
  clearStrip();
  delay(1000);
}

void chaseAllPixels() {
  for (uint16_t index = 0; index < LED_COUNT; ++index) {
    strip.clear();
    strip.setPixelColor(index, strip.Color(255, 255, 255));
    strip.show();
    delay(CHASE_STEP_MS);
  }
  clearStrip();
  delay(1500);
}
}  // namespace

void setup() {
  strip.begin();
  strip.setBrightness(BRIGHTNESS);
  clearStrip();
  delay(2000);
}

void loop() {
  showModuleOrder();
  showChainEndpoints();
  chaseAllPixels();
}
