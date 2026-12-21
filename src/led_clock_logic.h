#pragma once

#include <stdint.h>

namespace LedClockLogic {

constexpr uint16_t MAX_LED_COUNT = 256;
constexpr float THERMAL_CUTOFF_C = 75.0f;
constexpr float THERMAL_RESET_C = 70.0f;
constexpr uint8_t MIN_BRIGHTNESS_PERCENT = 3;

constexpr int DIGIT_WIDTH = 3;
constexpr int DIGIT_HEIGHT = 5;
constexpr int DIGIT_PAIR_GAP = 1;
constexpr int DIGIT_PAIR_WIDTH = DIGIT_WIDTH * 2 + DIGIT_PAIR_GAP;

// Compact 3x5 font is the only two-digit font that fits the default 8x15 matrix.
constexpr uint8_t DIGIT_GLYPHS[10][DIGIT_HEIGHT] = {
  {0b111, 0b101, 0b101, 0b101, 0b111}, // 0
  {0b010, 0b110, 0b010, 0b010, 0b111}, // 1
  {0b111, 0b001, 0b111, 0b100, 0b111}, // 2
  {0b111, 0b001, 0b111, 0b001, 0b111}, // 3
  {0b101, 0b101, 0b111, 0b001, 0b001}, // 4
  {0b111, 0b100, 0b111, 0b001, 0b111}, // 5
  {0b111, 0b100, 0b111, 0b101, 0b111}, // 6
  {0b111, 0b001, 0b010, 0b010, 0b010}, // 7
  {0b111, 0b101, 0b111, 0b101, 0b111}, // 8
  {0b111, 0b101, 0b111, 0b001, 0b111}  // 9
};

constexpr int CLOCK_DIGIT_WIDTH = 4;
constexpr int CLOCK_DIGIT_HEIGHT = 8;
constexpr int CLOCK_LOGICAL_WIDTH = 24;
constexpr int CLOCK_LOGICAL_HEIGHT = 8;
constexpr int CLOCK_COLON_X = 12;
constexpr int CLOCK_DIGIT_X[4] = {1, 6, 14, 19};

constexpr uint8_t CLOCK_DIGIT_GLYPHS[10][CLOCK_DIGIT_HEIGHT] = {
  {0b0110, 0b1001, 0b1001, 0b1001, 0b1001, 0b1001, 0b0110, 0b0000}, // 0
  {0b0010, 0b0110, 0b0010, 0b0010, 0b0010, 0b0010, 0b0111, 0b0000}, // 1
  {0b0110, 0b1001, 0b0001, 0b0010, 0b0100, 0b1000, 0b1111, 0b0000}, // 2
  {0b1110, 0b0001, 0b0001, 0b0110, 0b0001, 0b0001, 0b1110, 0b0000}, // 3
  {0b1001, 0b1001, 0b1001, 0b1111, 0b0001, 0b0001, 0b0001, 0b0000}, // 4
  {0b1111, 0b1000, 0b1000, 0b1110, 0b0001, 0b0001, 0b1110, 0b0000}, // 5
  {0b0111, 0b1000, 0b1000, 0b1110, 0b1001, 0b1001, 0b0110, 0b0000}, // 6
  {0b1111, 0b0001, 0b0010, 0b0010, 0b0100, 0b0100, 0b0100, 0b0000}, // 7
  {0b0110, 0b1001, 0b1001, 0b0110, 0b1001, 0b1001, 0b0110, 0b0000}, // 8
  {0b0110, 0b1001, 0b1001, 0b0111, 0b0001, 0b0001, 0b1110, 0b0000}  // 9
};

inline uint8_t clockDigitGlyph(uint8_t digit, int row) {
  if (digit > 9 || row < 0 || row >= CLOCK_DIGIT_HEIGHT) return 0;
  return CLOCK_DIGIT_GLYPHS[digit][row];
}

inline int clockDigitX(uint8_t position) {
  return position < 4 ? CLOCK_DIGIT_X[position] : -1;
}

inline bool landscapeClockFits(int width, int height) {
  return width >= CLOCK_LOGICAL_WIDTH && height >= CLOCK_LOGICAL_HEIGHT;
}

inline bool landscapeHardwareSupported(uint8_t columns, uint8_t rows) {
  return columns == 8 && rows == 24;
}

// Maps the 24 logical columns through three 8x8 modules. The selected first
// module changes only module order; each module keeps its own serpentine scan.
inline int landscapePixelIndex(uint8_t columns, uint8_t rows, int x, int y,
                               bool startAtBlock3) {
  if (columns != 8 || rows != 24 || x < 0 || x >= 24 || y < 0 || y >= 8) return -1;

  const int logicalBlock = x / 8;
  const int logicalRowInBlock = x % 8;

  // Landscape rotates the physical 8x24 matrix: logical X advances through
  // physical rows from top-to-bottom, or bottom-to-top for the second option.
  const int physicalBlock = startAtBlock3 ? 2 - logicalBlock : logicalBlock;
  const int physicalRowInBlock = startAtBlock3 ? 7 - logicalRowInBlock : logicalRowInBlock;
  const int physicalRow = physicalBlock * 8 + physicalRowInBlock;

  // The serpentine direction is determined by the physical row, not by the
  // logical X coordinate. This is essential when the landscape view is rotated.
  const int physicalColumn = (physicalRow & 1) ? 7 - y : y;
  return physicalRow * 8 + physicalColumn;
}

inline bool clockColonVisible(int second) {
  return second >= 0 && (second % 2) == 0;
}

inline uint8_t digitGlyph(uint8_t digit, int row) {
  if (digit > 9 || row < 0 || row >= DIGIT_HEIGHT) return 0;
  return DIGIT_GLYPHS[digit][row];
}

inline int centeredPairX(int logicalWidth) {
  return logicalWidth < DIGIT_PAIR_WIDTH ? -1 : (logicalWidth - DIGIT_PAIR_WIDTH) / 2;
}

inline uint8_t brightnessPercentToRaw(uint8_t percent) {
  if (percent < MIN_BRIGHTNESS_PERCENT) percent = MIN_BRIGHTNESS_PERCENT;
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

inline bool scheduleAllows(int currentMinute, int startMinute, int endMinute) {
  if (currentMinute < 0 || currentMinute >= 1440 ||
      startMinute < 0 || startMinute >= 1440 ||
      endMinute < 0 || endMinute >= 1440 || startMinute == endMinute) return false;
  if (startMinute < endMinute) return currentMinute >= startMinute && currentMinute < endMinute;
  return currentMinute >= startMinute || currentMinute < endMinute;
}

}  // namespace LedClockLogic
