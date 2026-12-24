#pragma once

#include <stdint.h>

namespace RelayStateLogic {

constexpr int RESTORE_CUTOFF_MINUTE = 7 * 60;

inline bool shouldPersist(bool timeValid, int minuteOfDay) {
  return timeValid && minuteOfDay >= 0 && minuteOfDay < 1440 &&
         minuteOfDay < RESTORE_CUTOFF_MINUTE;
}

inline bool shouldRestore(bool recordValid, uint32_t savedDayKey,
                          uint32_t currentDayKey, bool timeValid,
                          int minuteOfDay) {
  return recordValid && timeValid && savedDayKey == currentDayKey &&
         minuteOfDay >= 0 && minuteOfDay < RESTORE_CUTOFF_MINUTE;
}

}  // namespace RelayStateLogic
