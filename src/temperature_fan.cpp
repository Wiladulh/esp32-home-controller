#include "temperature_fan.h"

#include "config.h"
#include "fan.h"
#include "sensor.h"
#include "temperature_fan_logic.h"

#include <atomic>

namespace {
std::atomic<uint8_t> selectedSpeed{0};
bool initialized = false;
}

namespace TemperatureFan {

void begin() {
  selectedSpeed.store(0, std::memory_order_release);
  initialized = true;
}

void tick() {
  if (!initialized) return;
  const AppConfig& cfg = Config::ref();
  const TemperatureFanCfg& automatic = cfg.fan.temperature;
  if (!automatic.enabled || !cfg.fan.enabled || !Fan::isEnabled()) {
    selectedSpeed.store(0, std::memory_order_release);
    return;
  }
  if (Fan::manualOverride() || !Sensor::isFresh()) return;

  TemperatureFanLogic::Config logic;
  logic.maxSpeed = cfg.fan.maxSpeed;
  logic.hysteresisC = automatic.hysteresisC;
  for (uint8_t i = 0; i < FAN_MAX_SPEEDS; ++i) {
    logic.enabled[i] = automatic.speedEnabled[i];
    logic.thresholdC[i] = automatic.thresholdC[i];
  }
  if (!TemperatureFanLogic::validConfig(logic) ||
      !TemperatureFanLogic::hasEnabledSpeed(logic)) return;

  const uint8_t selected = TemperatureFanLogic::evaluate(
      selectedSpeed.load(std::memory_order_acquire), Sensor::lastTemp(), logic);
  selectedSpeed.store(selected, std::memory_order_release);
  if (Fan::isTransitioning()) return;

  const uint8_t current = Fan::getCommandedSpeed();
  const uint8_t next = TemperatureFanLogic::nextStep(current, selected);
  if (next != current) Fan::setAutoSpeedStep(next);
}

bool active() {
  const AppConfig cfg = Config::get();
  return cfg.fan.enabled && cfg.fan.temperature.enabled &&
         Fan::isEnabled() && !Fan::manualOverride() && Sensor::isFresh();
}

uint8_t targetSpeed() {
  return selectedSpeed.load(std::memory_order_acquire);
}

}  // namespace TemperatureFan
