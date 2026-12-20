// LED hardware test (env: led_test). Not part of the main firmware.
//
// Uses the same driver as the clock: Adafruit NeoPixel, GRB, 800 kHz, GPIO 27, 192 LEDs.
// Only this file is compiled in the led_test env (see build_src_filter in platformio.ini).
//
// Phase 1: lights LED 0, 1, 2, ... 191 one after another. Lit LEDs stay on, so the lit area
//          grows in order. Marker LEDs have their own colors to check orientation:
//          0 = red, 7 = green, 8 = blue, 63 = yellow, 64 = cyan, 191 = magenta.
// Phase 2: all LEDs show each test color for 500 ms, for 15 seconds.
// Then both phases repeat. Serial prints each step at 115200 baud.

#include <Adafruit_NeoPixel.h>

namespace {

constexpr uint8_t LED_PIN = 27;
constexpr uint16_t LED_COUNT = 192;
constexpr uint8_t TEST_BRIGHTNESS = 51;      // raw 0-255, about 20 %
constexpr uint16_t SEQUENCE_STEP_MS = 80;
constexpr uint32_t COLOR_PHASE_MS = 15000UL;
constexpr uint16_t COLOR_STEP_MS = 500;
constexpr uint16_t SEQUENCE_HOLD_MS = 2000;
constexpr uint32_t WHITE = 0xFFFFFF;

Adafruit_NeoPixel strip(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);

struct Marker {
  uint16_t index;
  uint32_t color;
};

constexpr Marker MARKERS[] = {
  {0, 0xFF0000},    // red
  {7, 0x00FF00},    // green
  {8, 0x0000FF},    // blue
  {63, 0xFFFF00},   // yellow
  {64, 0x00FFFF},   // cyan
  {191, 0xFF00FF},  // magenta
};

constexpr uint32_t COLORS[] = {
  0xFF0000, 0x00FF00, 0x0000FF, 0xFFFFFF, 0xFFFF00, 0x00FFFF, 0xFF00FF, 0xFF8000,
};
constexpr const char* COLOR_NAMES[] = {
  "red", "green", "blue", "white", "yellow", "cyan", "magenta", "orange",
};
constexpr uint8_t COLOR_COUNT = sizeof(COLORS) / sizeof(COLORS[0]);

uint32_t sequenceColor(uint16_t index) {
  for (const Marker& marker : MARKERS) {
    if (marker.index == index) return marker.color;
  }
  return WHITE;
}

void runSequencePhase() {
  strip.clear();
  strip.show();
  Serial.println("[test] phase 1: sequential, index 0 to 191");
  for (uint16_t i = 0; i < LED_COUNT; ++i) {
    strip.setPixelColor(i, sequenceColor(i));
    strip.show();
    Serial.printf("[test] index %u\n", i);
    delay(SEQUENCE_STEP_MS);
  }
  delay(SEQUENCE_HOLD_MS);
}

void runColorPhase() {
  Serial.println("[test] phase 2: all LEDs, colors for 15 s");
  const uint32_t startMs = millis();
  uint8_t colorIndex = 0;
  while (millis() - startMs < COLOR_PHASE_MS) {
    strip.fill(COLORS[colorIndex]);
    strip.show();
    Serial.printf("[test] color %s\n", COLOR_NAMES[colorIndex]);
    colorIndex = (colorIndex + 1) % COLOR_COUNT;
    delay(COLOR_STEP_MS);
  }
}

}  // namespace

void setup() {
  Serial.begin(115200);
  delay(500);
  strip.begin();
  strip.setBrightness(TEST_BRIGHTNESS);
  strip.clear();
  strip.show();
  Serial.printf("[test] led_test ready: GPIO %u, %u LEDs, brightness raw %u\n",
                (unsigned)LED_PIN, (unsigned)LED_COUNT, (unsigned)TEST_BRIGHTNESS);
}

void loop() {
  runSequencePhase();
  runColorPhase();
  Serial.println("[test] cycle done, repeating");
  strip.clear();
  strip.show();
  delay(1000);
}
