#pragma once

#include <Arduino.h>
#include "config.h"

namespace LedClock {
bool begin(const LedClockCfg& cfg);
void tick();
bool enabled();
uint8_t colorMode();
uint32_t manualColor();
uint8_t brightness();
void dashboardControls(int& mode, uint32_t& color, uint8_t& brightness, uint8_t& gradientSpeed);
uint8_t effectiveBrightness();
bool thermalProtectionEnabled();
bool thermalSensorReady();
bool thermalTripped();
float thermalTemperature();
bool setDashboardControls(int mode, uint32_t color, int brightness,
                          bool hasMode, bool hasColor, bool hasBrightness, bool hasGradientSpeed, int gradientSpeed,
                          String& error);
}
