#pragma once

// Pure logic for the LED matrix diagnostic firmware (env led_diag). No Arduino calls here,
// so the mapping, glyph and brightness rules can be tested on the host (test/led_diag_logic.cpp).
//
// Physical layout (confirmed by the user's chain table): three 8x8 panels stacked into one
// 8-column x 24-row block. Chain index runs row by row; with serpentine on, row 1 runs
// right-to-left (index 0 = value 1 at the top-right of the stack), row 2 left-to-right, and so on.

#include <stdint.h>

namespace DiagLogic {

constexpr int LED_COUNT = 192;
constexpr int STACK_COLS = 8;    // physical columns of the stack (one panel wide)
constexpr int STACK_ROWS = 24;   // physical rows of the stack (three panels tall)
constexpr int LANDSCAPE_W = 24;  // logical frame used by the clock
constexpr int LANDSCAPE_H = 8;
constexpr int MAX_RAW_BRIGHTNESS = 25;  // 10 % of 255, rounded down. Hard limit for every test.

struct Mapping {
  bool portrait = false;         // false: logical 24 x 8 (landscape); true: logical 8 x 24
  bool mirrorX = false;          // mirror the logical frame left-right
  bool mirrorY = false;          // mirror the logical frame top-bottom
  bool serpentine = true;        // rows alternate direction (zigzag)
  bool evenRowsReversed = true;  // with serpentine: stack rows 1, 3, 5... (r = 0, 2, 4...) run right-to-left
  bool chainReversed = false;    // reverse the whole chain order (index = 191 - index)
  // Formula from the NTP clock repo (Wiladulh/ntp-esp32-ws2812b), landscape frame only:
  // index = x*8 + (x odd ? 7-y : y). With the logical frame placed as the stack is laid out,
  // this matches the user's chain table. Ignores serpentine/evenRowsReversed.
  bool ntpXY = true;
};

inline int frameWidth(const Mapping& m) { return m.portrait ? STACK_COLS : LANDSCAPE_W; }
inline int frameHeight(const Mapping& m) { return m.portrait ? LANDSCAPE_W : LANDSCAPE_H; }

// Chain index of the logical pixel (x, y), or -1 when outside the frame.
inline int ledIndex(const Mapping& m, int x, int y) {
  const int w = frameWidth(m);
  const int h = frameHeight(m);
  if (x < 0 || y < 0 || x >= w || y >= h) return -1;
  if (m.ntpXY && !m.portrait) {
    const int xx = m.mirrorX ? (LANDSCAPE_W - 1 - x) : x;
    const int yy = m.mirrorY ? (LANDSCAPE_H - 1 - y) : y;
    int index = xx * LANDSCAPE_H + ((xx & 1) ? (LANDSCAPE_H - 1 - yy) : yy);
    if (m.chainReversed) index = LED_COUNT - 1 - index;
    return index;
  }
  int col;
  int row;
  if (m.portrait) {
    col = m.mirrorX ? (STACK_COLS - 1 - x) : x;
    row = m.mirrorY ? (STACK_ROWS - 1 - y) : y;
  } else {
    col = m.mirrorY ? (LANDSCAPE_H - 1 - y) : y;
    row = m.mirrorX ? (STACK_ROWS - 1 - x) : x;
  }
  const bool evenRow = (row & 1) == 0;
  const bool rowReversed = m.serpentine && (evenRow == m.evenRowsReversed);
  int index = row * STACK_COLS + (rowReversed ? (STACK_COLS - 1 - col) : col);
  if (m.chainReversed) index = LED_COUNT - 1 - index;
  return index;
}

// Brightness percent (0..10) to the NeoPixel raw value (0..25). Returns -1 when out of range.
inline int rawFromPercent(int percent) {
  if (percent < 0 || percent > 10) return -1;
  int raw = percent * 255 / 100;
  if (raw > MAX_RAW_BRIGHTNESS) raw = MAX_RAW_BRIGHTNESS;
  return raw;
}

// Digit bitmaps. One byte per row, bit (width-1) = leftmost column.
constexpr uint8_t GLYPH_5X7[10][7] = {
  {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // 0
  {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},  // 1
  {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},  // 2
  {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},  // 3
  {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},  // 4
  {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},  // 5
  {0x0E, 0x10, 0x10, 0x1E, 0x11, 0x11, 0x0E},  // 6
  {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},  // 7
  {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},  // 8
  {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x0E},  // 9
};

constexpr uint8_t GLYPH_4X7[10][7] = {
  {0x06, 0x09, 0x09, 0x09, 0x09, 0x09, 0x06},  // 0
  {0x02, 0x06, 0x02, 0x02, 0x02, 0x02, 0x07},  // 1
  {0x06, 0x09, 0x01, 0x02, 0x04, 0x08, 0x0F},  // 2
  {0x0F, 0x01, 0x02, 0x06, 0x01, 0x09, 0x06},  // 3
  {0x01, 0x03, 0x05, 0x09, 0x0F, 0x01, 0x01},  // 4
  {0x0F, 0x08, 0x0E, 0x01, 0x01, 0x09, 0x06},  // 5
  {0x06, 0x08, 0x08, 0x0E, 0x09, 0x09, 0x06},  // 6
  {0x0F, 0x01, 0x02, 0x02, 0x04, 0x04, 0x04},  // 7
  {0x06, 0x09, 0x09, 0x06, 0x09, 0x09, 0x06},  // 8
  {0x06, 0x09, 0x09, 0x07, 0x01, 0x01, 0x06},  // 9
};

enum Font : uint8_t { FONT_5X7 = 0, FONT_4X7 = 1 };

inline int glyphWidth(uint8_t font) { return font == FONT_4X7 ? 4 : 5; }
constexpr int GLYPH_HEIGHT = 7;

// Is pixel (row, col) of digit `digit` lit in the chosen font?
inline bool glyphPixel(uint8_t font, int digit, int row, int col) {
  if (digit < 0 || digit > 9 || row < 0 || row >= GLYPH_HEIGHT) return false;
  const int width = glyphWidth(font);
  if (col < 0 || col >= width) return false;
  const uint8_t bits = font == FONT_4X7 ? GLYPH_4X7[digit][row] : GLYPH_5X7[digit][row];
  return (bits >> (width - 1 - col)) & 1U;
}

// HH:MM text check. Returns false for anything that is not a valid 24-hour time.
inline bool validTime(const char* text) {
  if (text == nullptr) return false;
  for (int i = 0; i < 5; ++i) {
    if (text[i] == '\0') return false;
  }
  if (text[2] != ':' || text[5] != '\0') return false;
  const int digitPositions[4] = {0, 1, 3, 4};
  for (int i : digitPositions) {
    if (text[i] < '0' || text[i] > '9') return false;
  }
  const int hour = (text[0] - '0') * 10 + (text[1] - '0');
  const int minute = (text[3] - '0') * 10 + (text[4] - '0');
  return hour <= 23 && minute <= 59;
}

}  // namespace DiagLogic
