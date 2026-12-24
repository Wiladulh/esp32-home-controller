#pragma once

#include <stdint.h>

namespace LedClockLogic {

constexpr uint16_t MAX_LED_COUNT = 256;
constexpr float THERMAL_CUTOFF_C = 75.0f;
constexpr float THERMAL_RESET_C = 70.0f;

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

// Horizontal HH:MM layout for the landscape frame (24 columns x 8 rows, Progressive wiring,
// start corner 3). Verified on hardware with the standalone clock sketch. Bit 3 = leftmost column.
constexpr uint8_t CLOCK_GLYPH_W = 4;
constexpr uint8_t CLOCK_GLYPH_H = 7;
constexpr uint8_t CLOCK_GLYPH_4X7[10][7] = {
  {0x0F, 0x09, 0x09, 0x09, 0x09, 0x09, 0x0F},  // 0
  {0x0C, 0x04, 0x04, 0x04, 0x04, 0x04, 0x0F},  // 1
  {0x0F, 0x01, 0x01, 0x0F, 0x08, 0x08, 0x0F},  // 2
  {0x0F, 0x01, 0x01, 0x0F, 0x01, 0x01, 0x0F},  // 3
  {0x09, 0x09, 0x09, 0x0F, 0x01, 0x01, 0x01},  // 4
  {0x0F, 0x08, 0x08, 0x0F, 0x01, 0x01, 0x0F},  // 5
  {0x0F, 0x08, 0x08, 0x0F, 0x09, 0x09, 0x0F},  // 6
  {0x0F, 0x01, 0x01, 0x02, 0x04, 0x04, 0x04},  // 7
  {0x0F, 0x09, 0x09, 0x0F, 0x09, 0x09, 0x0F},  // 8
  {0x0F, 0x09, 0x09, 0x0F, 0x01, 0x01, 0x0F},  // 9
};

// Column of each HH:MM glyph and the two colon columns. Sketch positions, 24-column frame.
constexpr uint8_t CLOCK_X_HOUR_TENS = 0;
constexpr uint8_t CLOCK_X_HOUR_ONES = 5;
constexpr uint8_t CLOCK_X_COLON = 10;   // colon is 2 px wide: columns 10 and 11
constexpr uint8_t CLOCK_X_MIN_TENS = 13;
constexpr uint8_t CLOCK_X_MIN_ONES = 18;
constexpr uint8_t CLOCK_Y_TOP = 1;      // first glyph row
constexpr uint8_t CLOCK_Y_COLON_A = 2;  // colon dot rows
constexpr uint8_t CLOCK_Y_COLON_B = 5;

inline bool clockGlyphPixel(int digit, int row, int col) {
  if (digit < 0 || digit > 9 || row < 0 || row >= CLOCK_GLYPH_H || col < 0 || col >= CLOCK_GLYPH_W) {
    return false;
  }
  return (CLOCK_GLYPH_4X7[digit][row] >> (CLOCK_GLYPH_W - 1 - col)) & 1U;
}

// The horizontal HH:MM layout needs a landscape frame at least 22 columns wide and 8 rows tall.
inline bool horizontalClockFits(uint8_t columns, uint8_t rows, bool landscape) {
  if (!landscape) return false;
  return static_cast<int>(rows) >= 22 && static_cast<int>(columns) >= 8;
}

inline bool scheduleAllows(int currentMinute, int startMinute, int endMinute) {
  if (currentMinute < 0 || currentMinute >= 1440 ||
      startMinute < 0 || startMinute >= 1440 ||
      endMinute < 0 || endMinute >= 1440 || startMinute == endMinute) return false;
  if (startMinute < endMinute) return currentMinute >= startMinute && currentMinute < endMinute;
  return currentMinute >= startMinute || currentMinute < endMinute;
}

}  // namespace LedClockLogic
