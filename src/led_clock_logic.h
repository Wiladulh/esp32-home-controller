#pragma once

#include <stdint.h>

namespace LedClockLogic {

constexpr uint16_t MAX_LED_COUNT = 256;
constexpr float THERMAL_CUTOFF_C = 75.0f;
constexpr float THERMAL_RESET_C = 70.0f;

// The matrix is fixed: three 8x8 panels stacked vertically (8 columns x 24 rows).
constexpr uint8_t MATRIX_COLUMNS = 8;
constexpr uint8_t MATRIX_ROWS = 24;

constexpr uint8_t AUTO_PALETTE_SIZE = 6;
constexpr uint32_t AUTO_PALETTE[AUTO_PALETTE_SIZE] = {
  0xFF2020, 0xFF9A00, 0xD8FF00, 0x00E070, 0x008CFF, 0xB000FF
};

inline uint8_t brightnessPercentToRaw(uint8_t percent) {
  if (percent < 3) percent = 3;
  if (percent > 100) percent = 100;
  return static_cast<uint8_t>((static_cast<uint16_t>(percent) * 255U + 50U) / 100U);
}

inline bool thermalCutoffReached(float temperatureC) {
  return temperatureC >= THERMAL_CUTOFF_C;
}

inline bool thermalResetEligible(float temperatureC) {
  return temperatureC <= THERMAL_RESET_C;
}

inline bool validDimensions(uint8_t columns, uint8_t rows) {
  return columns >= 3 && rows >= 3 && columns <= 32 && rows <= 32 &&
         (columns >= 5 || rows >= 5) &&
         static_cast<uint16_t>(columns) * rows <= MAX_LED_COUNT;
}

inline int pixelIndex(uint8_t columns, uint8_t rows, int x, int y, bool landscape,
                      uint8_t startCorner = 0, uint8_t wiringPattern = 0,
                      bool reverseOrder = false) {
  const int logicalWidth = landscape ? rows : columns;
  const int logicalHeight = landscape ? columns : rows;
  if (x < 0 || y < 0 || x >= logicalWidth || y >= logicalHeight ||
      startCorner > 3 || wiringPattern > 1) return -1;

  int physicalX = landscape ? y : x;
  int physicalY = landscape ? static_cast<int>(rows) - 1 - x : y;

  // Corner describes where LED index 0 is physically mounted.
  if (startCorner == 1 || startCorner == 3) physicalX = static_cast<int>(columns) - 1 - physicalX;
  if (startCorner == 2 || startCorner == 3) physicalY = static_cast<int>(rows) - 1 - physicalY;

  const int rowOffset = physicalY * columns;
  const bool reverseRow = wiringPattern == 0 && (physicalY & 1);
  int index = rowOffset + (reverseRow ? static_cast<int>(columns) - 1 - physicalX : physicalX);
  if (reverseOrder) index = static_cast<int>(columns) * rows - 1 - index;
  return index;
}

// Landscape clock (24 x 8): HH:MM in 5x7 digits across the full width.
// 5 + 1 + 5 + 2 + 5 + 1 + 5 = 24 columns. The colon sits in the 2-column gap between the hour
// and the minute, so it touches the hour on one side (column 11 next to column 10).
constexpr uint8_t LANDSCAPE_WIDTH = 24;
constexpr uint8_t LANDSCAPE_HEIGHT = 8;
constexpr uint8_t BIG_GLYPH_W = 5;
constexpr uint8_t BIG_GLYPH_H = 7;
constexpr uint8_t BIG_X_H1 = 0;       // columns 0..4
constexpr uint8_t BIG_X_H2 = 6;       // columns 6..10
constexpr uint8_t BIG_COLON_X = 11;   // column 11 (column 12 blank)
constexpr uint8_t BIG_COLON_ROWS[2] = {2, 4};
constexpr uint8_t BIG_X_M1 = 13;      // columns 13..17
constexpr uint8_t BIG_X_M2 = 19;      // columns 19..23

// 5x7 digit bitmaps, one byte per row, bit 4 = leftmost column.
constexpr uint8_t GLYPH_5X7[10][7] = {
  {0x0E, 0x11, 0x13, 0x15, 0x19, 0x11, 0x0E},  // 0
  {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x0E},  // 1
  {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x1F},  // 2
  {0x1F, 0x02, 0x04, 0x02, 0x01, 0x11, 0x0E},  // 3
  {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02},  // 4
  {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x11, 0x0E},  // 5
  {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x0E},  // 6
  {0x1F, 0x01, 0x02, 0x04, 0x08, 0x08, 0x08},  // 7
  {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x0E},  // 8
  {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x02, 0x0C},  // 9
};

// Digit styles selectable in Config. Standard is the default.
enum DigitStyle : uint8_t {
  DIGIT_STANDARD = 0,      // 5x7 font as-is
  DIGIT_BOLD = 1,          // 5x7, every stroke also fills the column to its right
  DIGIT_ROUNDED = 2,       // 5x7 with the four corner pixels of the top and bottom rows removed
  DIGIT_DOTTED = 3,        // 5x7, checkerboard: one pixel in two
  DIGIT_SEVEN_SEGMENT = 4, // 5x7 seven-segment digits
  DIGIT_SMALL = 5,         // 3x5 font, centred vertically (one blank row above and below)
};
constexpr uint8_t DIGIT_STYLE_COUNT = 6;

// 3x5 digit bitmaps, one byte per row, bit 2 = leftmost column.
constexpr uint8_t GLYPH_3X5[10][5] = {
  {0x07, 0x05, 0x05, 0x05, 0x07},  // 0
  {0x02, 0x06, 0x02, 0x02, 0x07},  // 1
  {0x07, 0x01, 0x07, 0x04, 0x07},  // 2
  {0x07, 0x01, 0x07, 0x01, 0x07},  // 3
  {0x05, 0x05, 0x07, 0x01, 0x01},  // 4
  {0x07, 0x04, 0x07, 0x01, 0x07},  // 5
  {0x07, 0x04, 0x07, 0x05, 0x07},  // 6
  {0x07, 0x01, 0x01, 0x01, 0x01},  // 7
  {0x07, 0x05, 0x07, 0x05, 0x07},  // 8
  {0x07, 0x05, 0x07, 0x01, 0x07},  // 9
};

// Seven-segment masks: bit0 a (top), bit1 b (upper right), bit2 c (lower right),
// bit3 d (bottom), bit4 e (lower left), bit5 f (upper left), bit6 g (middle).
constexpr uint8_t SEVEN_SEGMENT[10] = {
  63,   // 0: a b c d e f
  6,    // 1: b c
  91,   // 2: a b d e g
  79,   // 3: a b c d g
  102,  // 4: b c f g
  109,  // 5: a c d f g
  125,  // 6: a c d e f g
  7,    // 7: a b c
  127,  // 8: all
  111,  // 9: a b c d f g
};

// Small style geometry (3x5 glyphs, 24 columns, 8 rows).
constexpr uint8_t SMALL_GLYPH_W = 3;
constexpr uint8_t SMALL_GLYPH_H = 5;
constexpr uint8_t SMALL_Y = 1;
constexpr uint8_t SMALL_X_H1 = 2;     // columns 2..4
constexpr uint8_t SMALL_X_H2 = 6;     // columns 6..8
constexpr uint8_t SMALL_COLON_X = 11;
constexpr uint8_t SMALL_X_M1 = 14;    // columns 14..16
constexpr uint8_t SMALL_X_M2 = 18;    // columns 18..20

// Is the pixel at (row, col) of digit `value` lit in the 5x7 standard font?
inline bool standardPixel(uint8_t value, int row, int col) {
  if (row < 0 || row >= BIG_GLYPH_H || col < 0 || col >= BIG_GLYPH_W) return false;
  return (GLYPH_5X7[value][row] >> (BIG_GLYPH_W - 1 - col)) & 1U;
}

// Is the pixel at (row, col) of digit `value` lit in the 5x7 seven-segment style?
inline bool sevenSegmentPixel(uint8_t value, int row, int col) {
  const uint8_t seg = SEVEN_SEGMENT[value];
  if (row == 0) return seg & 0x01;
  if (row == 3) return seg & 0x40;
  if (row == 6) return seg & 0x08;
  const bool left = col == 0;
  const bool right = col == BIG_GLYPH_W - 1;
  if (!left && !right) return false;
  if (row <= 2) return left ? (seg & 0x20) : (seg & 0x02);
  return left ? (seg & 0x10) : (seg & 0x04);
}

// Is the pixel at (row, col) of digit `value` lit for the chosen style?
// (row, col) is relative to the top-left of the glyph cell: 5x7 for every style except
// DIGIT_SMALL, which uses a 3x5 cell (see SMALL_GLYPH_W and SMALL_GLYPH_H).
inline bool digitPixel(uint8_t style, uint8_t value, int row, int col) {
  if (value > 9) return false;
  switch (style) {
    case DIGIT_BOLD:
      return standardPixel(value, row, col) || standardPixel(value, row, col - 1);
    case DIGIT_ROUNDED: {
      const bool corner = (row == 0 || row == BIG_GLYPH_H - 1) && (col == 0 || col == BIG_GLYPH_W - 1);
      return standardPixel(value, row, col) && !corner;
    }
    case DIGIT_DOTTED:
      return standardPixel(value, row, col) && ((row + col) % 2 == 0);
    case DIGIT_SEVEN_SEGMENT:
      return sevenSegmentPixel(value, row, col);
    case DIGIT_SMALL:
      if (row < 0 || row >= SMALL_GLYPH_H || col < 0 || col >= SMALL_GLYPH_W) return false;
      return (GLYPH_3X5[value][row] >> (SMALL_GLYPH_W - 1 - col)) & 1U;
    default:
      return standardPixel(value, row, col);
  }
}

inline bool scheduleAllows(int currentMinute, int startMinute, int endMinute) {
  if (currentMinute < 0 || currentMinute >= 1440 ||
      startMinute < 0 || startMinute >= 1440 ||
      endMinute < 0 || endMinute >= 1440 || startMinute == endMinute) return false;
  if (startMinute < endMinute) return currentMinute >= startMinute && currentMinute < endMinute;
  return currentMinute >= startMinute || currentMinute < endMinute;
}

}  // namespace LedClockLogic
