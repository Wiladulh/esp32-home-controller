#pragma once

#include <stdint.h>
#include "config_validation_logic.h"

namespace LedClockLogic {

constexpr uint16_t MAX_LED_COUNT = 256;
constexpr float THERMAL_CUTOFF_C = 75.0f;
constexpr float THERMAL_RESET_C = 70.0f;

inline uint8_t brightnessPercentToRaw(uint8_t percent) {
  if (percent < 5) percent = 5;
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
  return ConfigValidationLogic::validLandscapeMatrix(columns, rows);
}

inline int pixelIndex(uint8_t columns, uint8_t rows, int x, int y, bool landscape,
                      uint8_t startCorner = 0, bool reverseOrder = false) {
  const int logicalWidth = landscape ? rows : columns;
  const int logicalHeight = landscape ? columns : rows;
  if (x < 0 || y < 0 || x >= logicalWidth || y >= logicalHeight || startCorner > 3) return -1;

  // Progressive mapping copied from the physically verified Arduino sketch.
  // Portrait: physical (x, y) = (x, y).
  // Landscape: physical (x, y) = (columns - 1 - y, x).
  int physicalX = landscape ? static_cast<int>(columns) - 1 - y : x;
  int physicalY = landscape ? x : y;

  if (startCorner == 1 || startCorner == 3) physicalX = static_cast<int>(columns) - 1 - physicalX;
  if (startCorner == 2 || startCorner == 3) physicalY = static_cast<int>(rows) - 1 - physicalY;

  int index = physicalY * columns + physicalX;
  if (reverseOrder) index = static_cast<int>(columns) * rows - 1 - index;
  return index;
}

struct PortraitLayout {
  int hourTensY;
  int hourOnesY;
  int colonY;
  int minuteTensY;
  int minuteOnesY;
};

inline PortraitLayout portraitLayout(uint8_t rows) {
  const int height = rows;
  const int extraRows = height - 20;
  const int outerGap = extraRows >= 4 ? 1 : 0;
  const int middleGap = extraRows - 2 * outerGap;
  const int top = height > 24 ? (height - 24 + 1) / 2 : 0;
  const int hourTensY = top;
  const int hourOnesY = hourTensY + 5 + outerGap;
  const int colonY = hourOnesY + 5;
  const int minuteTensY = colonY + middleGap;
  const int minuteOnesY = minuteTensY + 5 + outerGap;
  return {hourTensY, hourOnesY, colonY, minuteTensY, minuteOnesY};
}

inline bool scheduleAllows(int currentMinute, int startMinute, int endMinute) {
  if (currentMinute < 0 || currentMinute >= 1440 ||
      startMinute < 0 || startMinute >= 1440 ||
      endMinute < 0 || endMinute >= 1440 || startMinute == endMinute) return false;
  if (startMinute < endMinute) return currentMinute >= startMinute && currentMinute < endMinute;
  return currentMinute >= startMinute || currentMinute < endMinute;
}

}  // namespace LedClockLogic
