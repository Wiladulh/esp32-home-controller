#pragma once

#include <time.h>

namespace RelayPolicy {

inline bool shouldApplyAutomatic(bool relayEnabled, bool manualOverride,
                                 bool currentState, bool requestedState) {
  return relayEnabled && !manualOverride && currentState != requestedState;
}

}  // namespace RelayPolicy
