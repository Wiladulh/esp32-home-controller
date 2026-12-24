#pragma once

#include <stdint.h>

namespace RelayStateLogic {

constexpr int RESTORE_CUTOFF_MINUTE = 7 * 60;

inline bool shouldPersist(bool timeValid, int minuteOfDay) {
  return timeValid && minuteOfDay >= 0 && minuteOfDay < 1440;
}

inline bool shouldRestore(bool recordValid, int64_t savedAt,
                          int64_t lastCutoffAt, int64_t now,
                          bool timeValid, int minuteOfDay) {
  return recordValid && timeValid &&
         minuteOfDay >= 0 && minuteOfDay < RESTORE_CUTOFF_MINUTE &&
         savedAt >= lastCutoffAt && savedAt <= now;
}

}  // namespace RelayStateLogic
