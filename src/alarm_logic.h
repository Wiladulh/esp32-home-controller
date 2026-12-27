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

inline uint16_t phaseDurationMs(uint8_t pattern, bool phaseOn) {
  if (pattern == 1) return 150;
  if (pattern == 2) return phaseOn ? 1000 : 500;
  return 500;
}

struct MelodyNote {
  uint16_t frequencyHz;
  uint16_t durationMs;
};

// Original retro-game fanfare; deliberately not a transcription of a game soundtrack.
inline constexpr MelodyNote RETRO_MELODY[] = {
    {784, 120}, {988, 120}, {1175, 120}, {1568, 240},
    {1175, 120}, {1318, 120}, {1047, 240}, {784, 120},
    {659, 120}, {784, 120}, {988, 120}, {1318, 240},
    {988, 120}, {1047, 120}, {784, 240}, {523, 360},
};
inline constexpr uint8_t RETRO_MELODY_COUNT =
    static_cast<uint8_t>(sizeof(RETRO_MELODY) / sizeof(RETRO_MELODY[0]));

inline const MelodyNote& retroMelodyNote(uint8_t index) {
  return RETRO_MELODY[index % RETRO_MELODY_COUNT];
}

inline bool shouldTriggerToday(uint32_t today, uint32_t lastTriggeredDay) {
  return today != 0 && today != lastTriggeredDay;
}

}  // namespace AlarmLogic
