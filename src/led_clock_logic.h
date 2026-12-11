#pragma once

#include <stdint.h>

namespace LedClockLogic {

constexpr uint16_t MAX_LED_COUNT = 256;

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
