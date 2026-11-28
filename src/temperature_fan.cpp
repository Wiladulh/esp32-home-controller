#include "temperature_fan.h"

#include "config.h"
#include "fan.h"
#include "sensor.h"
#include "temperature_fan_logic.h"

namespace {
uint8_t selectedSpeed = 0;
bool initialized = false;
}

namespace TemperatureFan {

void begin() {
  selectedSpeed = 0;
  initialized = true;
}

void tick() {
  if (!initialized) return;
  const AppConfig cfg = Config::get();
  const TemperatureFanCfg& automatic = cfg.fan.temperature;
  if (!automatic.enabled || !cfg.fan.enabled || !Fan::isEnabled()) {
    selectedSpeed = 0;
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

  selectedSpeed = TemperatureFanLogic::evaluate(selectedSpeed, Sensor::lastTemp(), logic);
  if (Fan::isTransitioning()) return;

  const uint8_t current = Fan::getCommandedSpeed();
  const uint8_t next = TemperatureFanLogic::nextStep(current, selectedSpeed);
  if (next != current) Fan::setAutoSpeedStep(next);
}

bool active() {
  const AppConfig cfg = Config::get();
  return cfg.fan.enabled && cfg.fan.temperature.enabled &&
         Fan::isEnabled() && !Fan::manualOverride() && Sensor::isFresh();
}

uint8_t targetSpeed() {
  return selectedSpeed;
}

}  // namespace TemperatureFan
