#pragma once
#include <Arduino.h>

namespace TemperatureFan {
void begin();
void tick();
bool active();
uint8_t targetSpeed();
}
