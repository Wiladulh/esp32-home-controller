#pragma once

#include <stdint.h>

namespace LedClockLogic {

constexpr uint16_t MAX_LED_COUNT = 256;
constexpr float THERMAL_CUTOFF_C = 75.0f;
constexpr float THERMAL_RESET_C = 70.0f;

// The matrix is fixed: three 8x8 panels stacked vertically (8 columns x 24 rows).
constexpr uint8_t MATRIX_COLUMNS = 8;
constexpr uint8_t MATRIX_ROWS = 24;
constexpr uint8_t PANEL_SIZE = 8;  // each panel is 8 x 8

// Numeric layout: three 3x5 lines, one per panel. Line 2 (the date) is drawn as a lit block.
constexpr uint8_t LINE_HEIGHT = 5;
constexpr uint8_t LINE_GAP = 2;
constexpr uint8_t FIRST_LINE_ROW = 2;
constexpr uint8_t DATE_LINE = 2;

constexpr uint8_t AUTO_PALETTE_SIZE = 6;
constexpr uint32_t AUTO_PALETTE[AUTO_PALETTE_SIZE] = {
  0xFF2020, 0xFF9A00, 0xD8FF00, 0x00E070, 0x008CFF, 0xB000FF
};

inline uint8_t brightnessPercentToRaw(uint8_t percent) {
  if (percent < 25) percent = 25;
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

// Top row of numeric line `line` (0..2) on the fixed 24-row matrix: 2, 9 and 16.
inline int stackedLineY(uint8_t line) {
  return FIRST_LINE_ROW + line * (LINE_HEIGHT + LINE_GAP);
}

// Automatic mode: the date uses the palette half a cycle away from the time, so the two
// colors never match at the same moment.
inline uint8_t dateColorPaletteIndex(uint8_t timeIndex) {
  return static_cast<uint8_t>((timeIndex + AUTO_PALETTE_SIZE / 2) % AUTO_PALETTE_SIZE);
}

// Landscape clock (24 x 8): HH:MM in 5x7 digits, one row blank. Each digit is 5 columns wide.
// The two colon dots sit in the 2-column gap between the hour and the minute.
constexpr uint8_t LANDSCAPE_WIDTH = 24;
constexpr uint8_t LANDSCAPE_HEIGHT = 8;
constexpr uint8_t BIG_GLYPH_W = 5;
constexpr uint8_t BIG_GLYPH_H = 7;
constexpr uint8_t BIG_X_H1 = 0;
constexpr uint8_t BIG_X_H2 = 6;
constexpr uint8_t BIG_COLON_X = 11;
constexpr uint8_t BIG_COLON_ROWS[2] = {2, 4};
constexpr uint8_t BIG_X_M1 = 13;
constexpr uint8_t BIG_X_M2 = 19;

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

inline bool scheduleAllows(int currentMinute, int startMinute, int endMinute) {
  if (currentMinute < 0 || currentMinute >= 1440 ||
      startMinute < 0 || startMinute >= 1440 ||
      endMinute < 0 || endMinute >= 1440 || startMinute == endMinute) return false;
  if (startMinute < endMinute) return currentMinute >= startMinute && currentMinute < endMinute;
  return currentMinute >= startMinute || currentMinute < endMinute;
}

}  // namespace LedClockLogic
