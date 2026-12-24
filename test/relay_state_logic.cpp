#include "relay_state_logic.h"

#include <cstdlib>
#include <iostream>

namespace {
int failures = 0;

void check(bool condition, const char* name) {
  if (condition) {
    std::cout << "PASS: " << name << '\n';
  } else {
    std::cerr << "FAIL: " << name << '\n';
    ++failures;
  }
}
}

int main() {
  constexpr int64_t yesterday0700 = 1766102400LL;
  constexpr int64_t previous0600 = 1766098800LL;
  constexpr int64_t previous2000 = 1766149200LL;
  constexpr int64_t today0600 = 1766185200LL;
  constexpr int64_t today0800 = 1766192400LL;

  check(RelayStateLogic::shouldPersist(true, 0),
        "state may persist at midnight when local time is valid");
  check(RelayStateLogic::shouldPersist(true, 1439),
        "state may persist at 23:59");
  check(!RelayStateLogic::shouldPersist(false, 360),
        "state is not persisted before NTP time is valid");
  check(!RelayStateLogic::shouldPersist(true, -1),
        "invalid minute is rejected");

  check(RelayStateLogic::shouldRestore(true, previous2000, yesterday0700,
                                       today0600, true, 360),
        "last night's state restores before 07:00 next morning");
  check(!RelayStateLogic::shouldRestore(true, previous0600, yesterday0700,
                                        today0600, true, 360),
        "state from before the previous 07:00 cutoff is expired");
  check(!RelayStateLogic::shouldRestore(true, previous2000, yesterday0700,
                                        today0800, true, 480),
        "state does not restore at or after 07:00");
  check(!RelayStateLogic::shouldRestore(true, previous2000, yesterday0700,
                                        today0600, false, 360),
        "state does not restore until NTP time is valid");
  check(!RelayStateLogic::shouldRestore(false, previous2000, yesterday0700,
                                        today0600, true, 360),
        "invalid saved record is rejected");
  check(!RelayStateLogic::shouldRestore(true, today0600, yesterday0700,
                                        today0600 - 1, true, 360),
        "future-dated saved state is rejected");

  if (failures != 0) {
    std::cerr << failures << " test(s) failed\n";
    return 1;
  }
  std::cout << "All relay state persistence tests passed\n";
  return 0;
}
