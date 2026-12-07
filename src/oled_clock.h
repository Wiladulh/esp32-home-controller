#pragma once

#include <Arduino.h>
#include "config.h"

namespace OledClock {
bool begin(OledDriver driver, int8_t sda, int8_t scl, uint8_t address, uint8_t width, uint8_t height);
void tick();
}
