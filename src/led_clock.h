#pragma once

#include <Arduino.h>
#include "config.h"

namespace LedClock {
bool begin(const LedClockCfg& cfg);
void tick();
bool enabled();
uint8_t colorMode();
uint32_t manualColor();
uint32_t manualDateColor();
uint8_t brightness();
uint8_t effectiveBrightness();
bool thermalProtectionEnabled();
bool thermalSensorReady();
bool thermalTripped();
float thermalTemperature();
bool setDashboardControls(int mode, uint32_t color, uint32_t dateColor, int brightness,
                          bool hasMode, bool hasColor, bool hasDateColor, bool hasBrightness,
                          String& error);
}
