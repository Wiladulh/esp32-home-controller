#include "relay_state_logic.h"

#include <cstdlib>
#include <iostream>

namespace {
int failures = 0;

void check(bool condition, const char* name) {
  if (condition) {
    std::cout << "PASS: " << name << '\\n';
  } else {
    std::cerr << "FAIL: " << name << '\\n';
    ++failures;
  }
}
}

int main() {
  constexpr uint32_t today = 2026360;
  constexpr uint32_t yesterday = 2026359;

  check(RelayStateLogic::shouldPersist(true, 0),
        "state may persist at midnight when local time is valid");
  check(RelayStateLogic::shouldPersist(true, 419),
        "state may persist at 06:59");
  check(!RelayStateLogic::shouldPersist(true, 420),
        "state is not persisted from 07:00 onward");
  check(!RelayStateLogic::shouldPersist(true, 1439),
        "state is not persisted late in the day");
  check(!RelayStateLogic::shouldPersist(false, 360),
        "state is not persisted before NTP time is valid");
  check(!RelayStateLogic::shouldPersist(true, -1),
        "invalid minute is rejected");

  check(RelayStateLogic::shouldRestore(true, today, today, true, 0),
        "same-day state restores after midnight");
  check(RelayStateLogic::shouldRestore(true, today, today, true, 419),
        "same-day state restores at 06:59");
  check(!RelayStateLogic::shouldRestore(true, today, today, true, 420),
        "same-day state does not restore at 07:00");
  check(!RelayStateLogic::shouldRestore(true, yesterday, today, true, 360),
        "yesterday state does not restore on a new day");
  check(!RelayStateLogic::shouldRestore(true, today, today, false, 360),
        "state does not restore until NTP time is valid");
  check(!RelayStateLogic::shouldRestore(false, today, today, true, 360),
        "invalid saved record is rejected");
  check(!RelayStateLogic::shouldRestore(true, today, today, true, -1),
        "invalid restore minute is rejected");

  if (failures != 0) {
    std::cerr << failures << " test(s) failed\\n";
    return 1;
  }
  std::cout << "All relay state persistence tests passed\\n";
  return 0;
}
