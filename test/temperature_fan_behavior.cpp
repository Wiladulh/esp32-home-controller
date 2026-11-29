#include "temperature_fan_logic.h"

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

TemperatureFanLogic::Config config() {
  TemperatureFanLogic::Config cfg;
  cfg.maxSpeed = 3;
  cfg.enabled[0] = true;
  cfg.enabled[1] = true;
  cfg.enabled[2] = true;
  cfg.thresholdC[0] = 27.0f;
  cfg.thresholdC[1] = 30.0f;
  cfg.thresholdC[2] = 33.0f;
  cfg.hysteresisC = 3.0f;
  return cfg;
}
}

int main() {
  auto cfg = config();

  check(TemperatureFanLogic::validConfig(cfg), "valid three-speed temperature configuration");
  check(TemperatureFanLogic::evaluate(0, 26.9f, cfg) == 0, "fan stays OFF below first threshold");
  check(TemperatureFanLogic::evaluate(0, 27.0f, cfg) == 1, "first threshold selects Speed 1");
  check(TemperatureFanLogic::evaluate(0, 33.0f, cfg) == 3, "initial high temperature selects highest eligible tier");
  check(TemperatureFanLogic::evaluate(1, 29.9f, cfg) == 1, "hysteresis prevents premature increase");
  check(TemperatureFanLogic::evaluate(1, 30.0f, cfg) == 2, "second threshold selects Speed 2");
  check(TemperatureFanLogic::evaluate(2, 27.0f, cfg) == 2, "three-degree hysteresis holds Speed 2 at lower boundary");
  check(TemperatureFanLogic::evaluate(2, 26.9f, cfg) == 1, "Speed 2 drops below threshold minus hysteresis");
  check(TemperatureFanLogic::evaluate(1, 24.0f, cfg) == 1, "Speed 1 holds at hysteresis boundary");
  check(TemperatureFanLogic::evaluate(1, 23.9f, cfg) == 0, "Speed 1 turns OFF below hysteresis boundary");

  cfg.enabled[1] = false;
  check(TemperatureFanLogic::validConfig(cfg), "disabled intermediate speed is allowed");
  check(TemperatureFanLogic::evaluate(1, 33.0f, cfg) == 3, "disabled speed is skipped as a selected tier");
  check(TemperatureFanLogic::nextStep(1, 3) == 2, "upshift toward Speed 3 advances only one physical level");
  check(TemperatureFanLogic::nextStep(2, 3) == 3, "second upshift completes sequential transition");
  check(TemperatureFanLogic::nextStep(3, 1) == 2, "downshift toward Speed 1 advances only one physical level");
  check(TemperatureFanLogic::nextStep(1, 0) == 0, "shutdown is one physical level at a time");

  cfg.thresholdC[2] = 26.0f;
  check(!TemperatureFanLogic::validConfig(cfg), "enabled speed thresholds must increase by speed number");
  cfg.thresholdC[2] = 33.0f;
  cfg.hysteresisC = 21.0f;
  check(!TemperatureFanLogic::validConfig(cfg), "hysteresis outside supported range is rejected");

  if (failures != 0) {
    std::cerr << failures << " test(s) failed\n";
    return 1;
  }
  std::cout << "All temperature fan behavior tests passed\n";
  return 0;
}
