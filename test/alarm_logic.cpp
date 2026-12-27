#include "alarm_logic.h"

#include <iostream>

int main() {
  if (!AlarmLogic::validMinute(0) || !AlarmLogic::validMinute(1439)) return 1;
  if (AlarmLogic::validMinute(-1) || AlarmLogic::validMinute(1440)) return 2;
  if (!AlarmLogic::dayEnabled(0x01, 0)) return 3;
  if (!AlarmLogic::dayEnabled(0x40, 6)) return 4;
  if (AlarmLogic::dayEnabled(0x01, 1)) return 5;
  if (AlarmLogic::dayEnabled(0x7F, 7)) return 6;
  if (!AlarmLogic::matchesMinute(420, 420, 0x7F, 1)) return 7;
  if (AlarmLogic::matchesMinute(419, 420, 0x7F, 1)) return 8;
  if (AlarmLogic::matchesMinute(420, 420, 0x01, 1)) return 9;
  if (!AlarmLogic::shouldTriggerToday(2026360, 2026359)) return 10;
  if (AlarmLogic::shouldTriggerToday(2026360, 2026360)) return 11;
  if (AlarmLogic::phaseDurationMs(0, true) != 500) return 12;
  if (AlarmLogic::phaseDurationMs(1, false) != 150) return 13;
  if (AlarmLogic::phaseDurationMs(2, true) != 1000) return 14;
  if (AlarmLogic::phaseDurationMs(2, false) != 500) return 15;
  if (AlarmLogic::shouldTriggerToday(0, 2026359)) return 16;
  if (AlarmLogic::RETRO_MELODY_COUNT != 16) return 17;
  if (AlarmLogic::retroMelodyNote(0).frequencyHz != 784) return 18;
  if (AlarmLogic::retroMelodyNote(3).frequencyHz != 1568) return 19;
  if (AlarmLogic::retroMelodyNote(15).durationMs != 360) return 20;
  if (AlarmLogic::retroMelodyNote(16).frequencyHz !=
      AlarmLogic::retroMelodyNote(0).frequencyHz) return 21;
  std::cout << "Local alarm schedule tests passed\n";
  return 0;
}
