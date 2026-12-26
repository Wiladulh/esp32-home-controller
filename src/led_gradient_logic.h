#pragma once

#include <cstdint>

namespace LedGradientLogic {

constexpr uint32_t MIN_CYCLE_MS = 12000UL;
constexpr uint32_t MAX_CYCLE_MS = 120000UL;

inline uint8_t clampSpeed(int speed) {
  return static_cast<uint8_t>(speed < 1 ? 1 : (speed > 10 ? 10 : speed));
}

inline uint32_t cycleDurationMs(int speed) {
  return MAX_CYCLE_MS / clampSpeed(speed);
}

inline uint16_t hueAt(uint32_t nowMs, int speed) {
  const uint32_t cycle = cycleDurationMs(speed);
  return static_cast<uint16_t>((static_cast<uint64_t>(nowMs % cycle) * 65535ULL) / cycle);
}

}  // namespace LedGradientLogic
