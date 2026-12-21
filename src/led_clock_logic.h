#pragma once

#include <stdint.h>

namespace LedClockLogic {

constexpr uint16_t MAX_LED_COUNT = 256;
constexpr float THERMAL_CUTOFF_C = 75.0f;
constexpr float THERMAL_RESET_C = 70.0f;

// The matrix is fixed: three 8x8 panels stacked vertically (8 columns x 24 rows),
// rotated 90 degrees into a 24 x 8 landscape display.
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

// Converts logical (x, y) coordinates into physical WS2812B LED index.
// Supports:
//   wiringPattern == 0 : serpentine (zigzag)
//   wiringPattern == 1 : progressive (non-zigzag)
// startCorner:
//   0 = top-left, 1 = top-right, 2 = bottom-left, 3 = bottom-right
inline int pixelIndex(uint8_t columns, uint8_t rows, int x, int y, bool landscape,
                      uint8_t startCorner = 0, uint8_t wiringPattern = 0,
                      bool reverseOrder = false) {
  const int w = landscape ? rows : columns;
  const int h = landscape ? columns : rows;
  if (x < 0 || y < 0 || x >= w || y >= h ||
      startCorner > 3 || wiringPattern > 1) return -1;

  // Physical chain: `columns` LEDs per row, `rows` rows (three stacked 8x8 panels).
  // Landscape shows the stack rotated 90 degrees: logical x runs along the stack's rows.
  int physX = landscape ? y : x;
  int physY = landscape ? static_cast<int>(rows) - 1 - x : y;
  if (startCorner == 1 || startCorner == 3) physX = static_cast<int>(columns) - 1 - physX;
  if (startCorner == 2 || startCorner == 3) physY = static_cast<int>(rows) - 1 - physY;

  const bool reverseRow = wiringPattern == 0 && (physY & 1);
  int index = physY * static_cast<int>(columns) +
              (reverseRow ? static_cast<int>(columns) - 1 - physX : physX);
  if (reverseOrder) index = static_cast<int>(columns) * rows - 1 - index;
  return index;
}

// Landscape display dimensions (24 x 8).
constexpr uint8_t LANDSCAPE_WIDTH = 24;
constexpr uint8_t LANDSCAPE_HEIGHT = 8;

// ---------------------------------------------------------------------------
// 5x7 geometry (HH:MM = 5 + 1 + 5 + 2 + 5 + 1 + 5 = 24 columns)
// ---------------------------------------------------------------------------
constexpr uint8_t BIG_GLYPH_W = 5;
constexpr uint8_t BIG_GLYPH_H = 7;
constexpr uint8_t BIG_Y = 0;
constexpr uint8_t BIG_X_H1 = 0;       // columns 0..4
constexpr uint8_t BIG_X_H2 = 6;       // columns 6..10
constexpr uint8_t BIG_COLON_X = 11;   // column 11 (column 12 blank)
constexpr uint8_t BIG_COLON_ROWS[2] = {2, 4};
constexpr uint8_t BIG_X_M1 = 13;      // columns 13..17
constexpr uint8_t BIG_X_M2 = 19;      // columns 19..23

// ---------------------------------------------------------------------------
// 4x7 geometry (HH:MM = 4 + 1 + 4 + 1 + 1 + 1 + 4 + 1 + 4 = 21 columns)
// Centered across 24 columns with balanced 3-column colon gap.
// ---------------------------------------------------------------------------
constexpr uint8_t MED_GLYPH_W = 4;
constexpr uint8_t MED_GLYPH_H = 7;
constexpr uint8_t MED_Y = 0;
constexpr uint8_t MED_X_H1 = 1;       // columns 1..4
constexpr uint8_t MED_X_H2 = 6;       // columns 6..9
constexpr uint8_t MED_COLON_X = 11;   // column 11 (10 and 12 blank)
constexpr uint8_t MED_COLON_ROWS[2] = {2, 4};
constexpr uint8_t MED_X_M1 = 13;      // columns 13..16
constexpr uint8_t MED_X_M2 = 18;      // columns 18..21

// ---------------------------------------------------------------------------
// 3x5 geometry (HH:MM centered vertically with 1 blank row top/bottom)
// ---------------------------------------------------------------------------
constexpr uint8_t SMALL_GLYPH_W = 3;
constexpr uint8_t SMALL_GLYPH_H = 5;
constexpr uint8_t SMALL_Y = 1;
constexpr uint8_t SMALL_X_H1 = 2;     // columns 2..4
constexpr uint8_t SMALL_X_H2 = 6;     // columns 6..8
constexpr uint8_t SMALL_COLON_X = 11; // column 11 (9..10 and 12..13 blank)
constexpr uint8_t SMALL_COLON_ROWS[2] = {2, 4};
constexpr uint8_t SMALL_X_M1 = 14;    // columns 14..16
constexpr uint8_t SMALL_X_M2 = 18;    // columns 18..20

// Clean 5x7 digit bitmaps (no diagonal slash inside 0), bit 4 = leftmost column.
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

// Clean 4x7 digit bitmaps, bit 3 = leftmost column.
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

// 3x5 digit bitmaps, bit 2 = leftmost column.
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

// Font sizes selectable in the WebUI (ledClock.fontSize).
//   0 = 5x7 glyphs, one blank row above and below (the default)
//   1 = 5x8 glyphs, using all eight matrix rows
constexpr uint8_t FONT_5X7 = 0;
constexpr uint8_t FONT_5X8 = 1;

// 5x8 digit bitmaps, one byte per row, bit 4 = leftmost column.
constexpr uint8_t GLYPH_5X8[10][8] = {
  {0x0E, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x0E},  // 0
  {0x04, 0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0E},  // 1
  {0x0E, 0x11, 0x01, 0x02, 0x04, 0x08, 0x10, 0x1F},  // 2
  {0x0E, 0x11, 0x01, 0x06, 0x01, 0x01, 0x11, 0x0E},  // 3
  {0x02, 0x06, 0x0A, 0x12, 0x1F, 0x02, 0x02, 0x02},  // 4
  {0x1F, 0x10, 0x1E, 0x01, 0x01, 0x01, 0x11, 0x0E},  // 5
  {0x06, 0x08, 0x10, 0x1E, 0x11, 0x11, 0x11, 0x0E},  // 6
  {0x1F, 0x01, 0x02, 0x02, 0x04, 0x04, 0x08, 0x08},  // 7
  {0x0E, 0x11, 0x11, 0x0E, 0x11, 0x11, 0x11, 0x0E},  // 8
  {0x0E, 0x11, 0x11, 0x0F, 0x01, 0x01, 0x02, 0x0C},  // 9
};
constexpr uint8_t FONT8_COLON_ROWS[2] = {2, 5};
constexpr uint8_t FONT8_HEIGHT = 8;
constexpr uint8_t FONT8_WIDTH = 5;

// Is the pixel at (row, col) of digit `value` lit in the 5x8 font?
inline bool font8Pixel(uint8_t value, int row, int col) {
  if (value > 9 || row < 0 || row >= FONT8_HEIGHT || col < 0 || col >= FONT8_WIDTH) return false;
  return (GLYPH_5X8[value][row] >> (FONT8_WIDTH - 1 - col)) & 1U;
}

// Three 8x8 panels, 64 LEDs each, in chain order (panel 1 is the one on the data pin).
// panelMask bit 0 = panel 1, bit 1 = panel 2, bit 2 = panel 3.
constexpr uint8_t PANEL_COUNT = 3;
constexpr int PANEL_LED_COUNT = 64;
constexpr uint8_t PANEL_MASK_ALL = 0x07;

inline bool panelEnabled(uint8_t panelMask, int index) {
  if (index < 0) return false;
  const int panel = index / PANEL_LED_COUNT;
  if (panel >= PANEL_COUNT) return false;
  return (panelMask >> panel) & 1U;
}

// Digit styles selectable in Config. Standard (5x7) is the default.
enum DigitStyle : uint8_t {
  DIGIT_STANDARD = 0,      // 5x7 clean standard font
  DIGIT_BOLD = 1,          // 5x7, thickened stroke
  DIGIT_ROUNDED = 2,       // 5x7 with corners softened
  DIGIT_COMPACT_4X7 = 3,   // 4x7 clear font with balanced 3-col colon gap
  DIGIT_SEVEN_SEGMENT = 4, // 5x7 seven-segment digits
  DIGIT_SMALL = 5,         // 3x5 font centered vertically
};
constexpr uint8_t DIGIT_STYLE_COUNT = 6;

inline uint8_t glyphWidth(uint8_t style) {
  if (style == DIGIT_SMALL) return SMALL_GLYPH_W;
  if (style == DIGIT_COMPACT_4X7) return MED_GLYPH_W;
  return BIG_GLYPH_W;
}

inline uint8_t glyphHeight(uint8_t style) {
  if (style == DIGIT_SMALL) return SMALL_GLYPH_H;
  if (style == DIGIT_COMPACT_4X7) return MED_GLYPH_H;
  return BIG_GLYPH_H;
}

inline bool standardPixel(uint8_t value, int row, int col) {
  if (row < 0 || row >= BIG_GLYPH_H || col < 0 || col >= BIG_GLYPH_W) return false;
  return (GLYPH_5X7[value][row] >> (BIG_GLYPH_W - 1 - col)) & 1U;
}

inline bool compact4x7Pixel(uint8_t value, int row, int col) {
  if (row < 0 || row >= MED_GLYPH_H || col < 0 || col >= MED_GLYPH_W) return false;
  return (GLYPH_4X7[value][row] >> (MED_GLYPH_W - 1 - col)) & 1U;
}

inline bool sevenSegmentPixel(uint8_t value, int row, int col) {
  const uint8_t seg = SEVEN_SEGMENT[value];
  if (row == 0) return (seg & 0x01) != 0;
  if (row == 3) return (seg & 0x40) != 0;
  if (row == 6) return (seg & 0x08) != 0;
  const bool left = col == 0;
  const bool right = col == BIG_GLYPH_W - 1;
  if (!left && !right) return false;
  if (row <= 2) return left ? ((seg & 0x20) != 0) : ((seg & 0x02) != 0);
  return left ? ((seg & 0x10) != 0) : ((seg & 0x04) != 0);
}

inline bool digitPixel(uint8_t style, uint8_t value, int row, int col) {
  if (value > 9) return false;
  switch (style) {
    case DIGIT_BOLD:
      return standardPixel(value, row, col) || standardPixel(value, row, col - 1);
    case DIGIT_ROUNDED: {
      const bool corner = (row == 0 || row == BIG_GLYPH_H - 1) &&
                          (col == 0 || col == BIG_GLYPH_W - 1);
      return standardPixel(value, row, col) && !corner;
    }
    case DIGIT_COMPACT_4X7:
      return compact4x7Pixel(value, row, col);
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