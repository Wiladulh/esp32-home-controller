#pragma once

#include <cstdint>

namespace AlarmLogic {

inline bool validMinute(int minute) {
  return minute >= 0 && minute < 24 * 60;
}

inline bool dayEnabled(uint8_t daysMask, int weekday) {
  return weekday >= 0 && weekday <= 6 &&
         (daysMask & static_cast<uint8_t>(1U << weekday)) != 0;
}

inline bool matchesMinute(int currentMinute, int targetMinute,
                          uint8_t daysMask, int weekday) {
  return validMinute(currentMinute) && validMinute(targetMinute) &&
         currentMinute == targetMinute && dayEnabled(daysMask, weekday);
}

inline bool shouldTriggerToday(uint32_t today, uint32_t lastTriggeredDay) {
  return today != 0 && today != lastTriggeredDay;
}

}  // namespace AlarmLogic
