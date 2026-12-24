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

  check(RelayStateLogic::shouldRestore(true, previous2000, yesterday0700,
                                       today0600, true, 360),
        "last night's state restores before 07:00 next morning");
  check(!RelayStateLogic::shouldRestore(true, previous0600, yesterday0700,
                                        today0600, true, 360),
        "state from before the previous 07:00 cutoff is expired");
  constexpr int64_t today0700 = today0800 - 3600;
  constexpr int64_t today0900 = today0800 + 3600;
  check(!RelayStateLogic::shouldRestore(true, previous2000, today0700,
                                        today0800, true, 480),
        "previous day's manual state is expired after today's 07:00 cutoff");
  check(RelayStateLogic::shouldRestore(true, today0800, today0700,
                                       today0900, true, 540),
        "manual state created after 07:00 restores after a same-day restart");
  check(!RelayStateLogic::shouldRestore(true, previous2000, yesterday0700,
                                        today0600, false, 360),
        "state waits for valid local time before restore");
  check(RelayStateLogic::shouldRestore(true, 0, yesterday0700,
                                       today0600, true, 360),
        "manual state saved before NTP sync restores before 07:00");
  check(!RelayStateLogic::shouldRestore(false, previous2000, yesterday0700,
                                        today0600, true, 360),
        "invalid saved record is rejected");
  check(!RelayStateLogic::shouldRestore(true, today0600, yesterday0700,
                                        today0600 - 1, true, 360),
        "future-dated saved state is rejected");
  check(!RelayStateLogic::shouldRestore(true, 0, yesterday0700,
                                        today0800, true, 480),
        "unknown timestamp never restores at or after 07:00");

  check(RelayStateLogic::shouldKeepManualOverrideAtCutoff(
            true, today0800, today0800 - 3600),
        "manual command timestamped after 07:00 survives that day's cutoff check");
  check(!RelayStateLogic::shouldKeepManualOverrideAtCutoff(
            true, previous2000, today0800 - 3600),
        "manual override from before 07:00 is cleared at the cutoff");
  check(!RelayStateLogic::shouldKeepManualOverrideAtCutoff(
            false, today0800, today0800 - 3600),
        "a relay without manual override is not preserved by cutoff");

  check(RelayStateLogic::shouldSkipPersistedRestore(true, true),
        "a manual command in this boot supersedes that relay's saved state");
  check(!RelayStateLogic::shouldSkipPersistedRestore(true, false),
        "untouched relays retain their saved restore candidate");
  check(!RelayStateLogic::shouldSkipPersistedRestore(false, true),
        "a new manual relay command does not require a saved-state restore");

  if (failures != 0) {
    std::cerr << failures << " test(s) failed\n";
    return 1;
  }
  std::cout << "All relay state persistence tests passed\n";
  return 0;
}
