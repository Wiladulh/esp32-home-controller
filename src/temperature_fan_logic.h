#pragma once
#include <cmath>
#include <cstdint>

namespace TemperatureFanLogic {

struct Config {
  uint8_t maxSpeed = 0;
  bool enabled[3] = {false, false, false};
  float thresholdC[3] = {0.0f, 0.0f, 0.0f};
  float hysteresisC = 3.0f;
};

inline bool validConfig(const Config& cfg) {
  if (cfg.maxSpeed < 2 || cfg.maxSpeed > 3 ||
      !std::isfinite(cfg.hysteresisC) || cfg.hysteresisC < 0.0f ||
      cfg.hysteresisC > 20.0f) return false;

  bool havePrevious = false;
  float previous = 0.0f;
  for (uint8_t i = 0; i < 3; ++i) {
    if (!cfg.enabled[i]) continue;
    if (i >= cfg.maxSpeed || !std::isfinite(cfg.thresholdC[i]) ||
        cfg.thresholdC[i] < -40.0f || cfg.thresholdC[i] > 125.0f) return false;
    if (havePrevious && cfg.thresholdC[i] <= previous) return false;
    previous = cfg.thresholdC[i];
    havePrevious = true;
  }
  return true;
}

inline bool hasEnabledSpeed(const Config& cfg) {
  for (uint8_t i = 0; i < cfg.maxSpeed && i < 3; ++i) {
    if (cfg.enabled[i]) return true;
  }
  return false;
}

inline uint8_t evaluate(uint8_t selectedSpeed, float temperatureC, const Config& cfg) {
  if (!validConfig(cfg) || !std::isfinite(temperatureC)) return selectedSpeed;
  if (selectedSpeed > cfg.maxSpeed ||
      (selectedSpeed > 0 && !cfg.enabled[selectedSpeed - 1])) selectedSpeed = 0;

  if (selectedSpeed == 0) {
    for (uint8_t i = 0; i < cfg.maxSpeed; ++i) {
      if (cfg.enabled[i] && temperatureC >= cfg.thresholdC[i]) selectedSpeed = i + 1;
    }
    return selectedSpeed;
  }

  while (selectedSpeed < cfg.maxSpeed) {
    uint8_t nextEnabled = 0;
    for (uint8_t i = selectedSpeed; i < cfg.maxSpeed; ++i) {
      if (cfg.enabled[i]) {
        nextEnabled = i + 1;
        break;
      }
    }
    if (nextEnabled == 0 || temperatureC < cfg.thresholdC[nextEnabled - 1]) break;
    selectedSpeed = nextEnabled;
  }

  while (selectedSpeed > 0 &&
         temperatureC < cfg.thresholdC[selectedSpeed - 1] - cfg.hysteresisC) {
    uint8_t previousEnabled = 0;
    for (int i = static_cast<int>(selectedSpeed) - 2; i >= 0; --i) {
      if (cfg.enabled[i]) {
        previousEnabled = static_cast<uint8_t>(i + 1);
        break;
      }
    }
    selectedSpeed = previousEnabled;
  }
  return selectedSpeed;
}

inline uint8_t nextStep(uint8_t currentSpeed, uint8_t targetSpeed) {
  if (targetSpeed > currentSpeed) return static_cast<uint8_t>(currentSpeed + 1);
  if (targetSpeed < currentSpeed) return static_cast<uint8_t>(currentSpeed - 1);
  return currentSpeed;
}

}  // namespace TemperatureFanLogic
