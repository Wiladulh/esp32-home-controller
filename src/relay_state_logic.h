#pragma once

#include <stdint.h>

namespace RelayStateLogic {

constexpr int RESTORE_CUTOFF_MINUTE = 7 * 60;

inline bool shouldRestore(bool recordValid, int64_t savedAt,
                          int64_t lastCutoffAt, int64_t now,
                          bool timeValid, int minuteOfDay) {
  return recordValid && timeValid && minuteOfDay >= 0 &&
         (savedAt == 0
              ? minuteOfDay < RESTORE_CUTOFF_MINUTE
              : (savedAt >= lastCutoffAt && savedAt <= now));
}

inline bool shouldKeepManualOverrideAtCutoff(bool manualOverride,
                                             int64_t overrideAt,
                                             int64_t cutoffAt) {
  return manualOverride && overrideAt >= cutoffAt;
}

inline bool shouldSkipPersistedRestore(bool hasSavedState,
                                       bool manualChangedThisBoot) {
  return hasSavedState && manualChangedThisBoot;
}

}  // namespace RelayStateLogic
