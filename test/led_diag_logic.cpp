// Host tests for src/diag/led_diag_logic.h (env led_diag firmware logic).
// Build: g++ -std=c++17 -Wall -Wextra -I src test/led_diag_logic.cpp -o led_diag_logic_test

#include "diag/led_diag_logic.h"

#include <cassert>
#include <cstdint>

using namespace DiagLogic;

namespace {

// The chain table supplied by the user: row (top to bottom) and column (left to right) -> LED number (1-based).
constexpr int USER_TABLE[24][8] = {
  {8, 7, 6, 5, 4, 3, 2, 1}, {9, 10, 11, 12, 13, 14, 15, 16}, {24, 23, 22, 21, 20, 19, 18, 17},
  {25, 26, 27, 28, 29, 30, 31, 32}, {40, 39, 38, 37, 36, 35, 34, 33}, {41, 42, 43, 44, 45, 46, 47, 48},
  {56, 55, 54, 53, 52, 51, 50, 49}, {57, 58, 59, 60, 61, 62, 63, 64}, {72, 71, 70, 69, 68, 67, 66, 65},
  {73, 74, 75, 76, 77, 78, 79, 80}, {88, 87, 86, 85, 84, 83, 82, 81}, {89, 90, 91, 92, 93, 94, 95, 96},
  {104, 103, 102, 101, 100, 99, 98, 97}, {105, 106, 107, 108, 109, 110, 111, 112},
  {120, 119, 118, 117, 116, 115, 114, 113}, {121, 122, 123, 124, 125, 126, 127, 128},
  {136, 135, 134, 133, 132, 131, 130, 129}, {137, 138, 139, 140, 141, 142, 143, 144},
  {152, 151, 150, 149, 148, 147, 146, 145}, {153, 154, 155, 156, 157, 158, 159, 160},
  {168, 167, 166, 165, 164, 163, 162, 161}, {169, 170, 171, 172, 173, 174, 175, 176},
  {184, 183, 182, 181, 180, 179, 178, 177}, {185, 186, 187, 188, 189, 190, 191, 192},
};

}  // namespace

int main() {
  // 1. Portrait frame with default options must reproduce the user's chain table exactly.
  Mapping table;
  table.portrait = true;
  for (int r = 0; r < 24; ++r) {
    for (int c = 0; c < 8; ++c) {
      assert(ledIndex(table, c, r) == USER_TABLE[r][c] - 1);
    }
  }

  // 2. Every mapping option combination is a bijection: each chain index is used exactly once.
  for (int bits = 0; bits < 128; ++bits) {
    Mapping m;
    m.portrait = bits & 1;
    m.mirrorX = bits & 2;
    m.mirrorY = bits & 4;
    m.serpentine = bits & 8;
    m.evenRowsReversed = bits & 16;
    m.chainReversed = bits & 32;
    m.ntpXY = bits & 64;
    bool seen[LED_COUNT] = {};
    for (int y = 0; y < frameHeight(m); ++y) {
      for (int x = 0; x < frameWidth(m); ++x) {
        const int index = ledIndex(m, x, y);
        assert(index >= 0 && index < LED_COUNT);
        assert(!seen[index]);
        seen[index] = true;
      }
    }
    for (int i = 0; i < LED_COUNT; ++i) assert(seen[i]);
  }

  // 3. Landscape frame is 24 x 8 and outside coordinates are rejected.
  Mapping land;
  assert(frameWidth(land) == 24 && frameHeight(land) == 8);
  assert(ledIndex(land, -1, 0) == -1 && ledIndex(land, 24, 0) == -1 && ledIndex(land, 0, 8) == -1);

  // 3b. NTP repo formula: index = x*8 + (x odd ? 7-y : y). It matches the user's table when
  // logical (x, y) sits on stack position (col = 7-y, row = x).
  Mapping ntp;
  ntp.ntpXY = true;
  for (int y = 0; y < 8; ++y) {
    for (int x = 0; x < 24; ++x) {
      assert(ledIndex(ntp, x, y) == x * 8 + ((x & 1) ? (7 - y) : y));
      assert(USER_TABLE[x][7 - y] - 1 == ledIndex(ntp, x, y));
    }
  }

  // 4. Mirror X on the portrait frame reverses the columns; mirror Y reverses the rows.
  Mapping mx = table;
  mx.mirrorX = true;
  assert(ledIndex(mx, 0, 0) == ledIndex(table, 7, 0));
  Mapping my = table;
  my.mirrorY = true;
  assert(ledIndex(my, 0, 0) == ledIndex(table, 0, 23));

  // 5. Brightness: 0 % to 10 % only, raw value never above 25 (10 % of 255, rounded down).
  assert(rawFromPercent(0) == 0);
  assert(rawFromPercent(5) == 12);
  assert(rawFromPercent(10) == 25);
  assert(rawFromPercent(11) == -1);
  assert(rawFromPercent(-1) == -1);
  for (int p = 0; p <= 10; ++p) assert(rawFromPercent(p) <= MAX_RAW_BRIGHTNESS);

  // 6. Glyphs: every digit is distinct in both fonts, and the 4x7 font stays inside its 4 columns.
  const uint8_t fonts[2] = {FONT_5X7, FONT_4X7};
  for (uint8_t font : fonts) {
    for (int d = 0; d < 10; ++d) {
      for (int e = d + 1; e < 10; ++e) {
        bool same = true;
        for (int r = 0; r < GLYPH_HEIGHT; ++r) {
          same = same && glyphPixel(font, d, r, 0) == glyphPixel(font, e, r, 0) &&
                 glyphPixel(font, d, r, 1) == glyphPixel(font, e, r, 1) &&
                 glyphPixel(font, d, r, 2) == glyphPixel(font, e, r, 2) &&
                 glyphPixel(font, d, r, 3) == glyphPixel(font, e, r, 3) &&
                 glyphPixel(font, d, r, 4) == glyphPixel(font, e, r, 4);
        }
        assert(!same);
      }
    }
  }
  assert(!glyphPixel(FONT_4X7, 1, 0, 4));  // 4x7 has no fifth column
  assert(glyphPixel(FONT_5X7, 8, 3, 2));    // centre of an 8

  // 7. Time text validation.
  assert(validTime("12:34"));
  assert(validTime("00:00"));
  assert(validTime("23:59"));
  assert(!validTime("24:00"));
  assert(!validTime("12:60"));
  assert(!validTime("1234:"));
  assert(!validTime("12-34"));
  assert(!validTime("12:3"));
  assert(!validTime(nullptr));

  return 0;
}
