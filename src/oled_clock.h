#pragma once

#include <Arduino.h>

namespace OledClock {
bool begin(int8_t sda, int8_t scl, uint8_t address, uint8_t width, uint8_t height);
void tick();
}
