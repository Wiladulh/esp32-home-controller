#pragma once
#include <Arduino.h>
#include <functional>
#include "config.h"

// One temperature sensor per device: DHT11, DHT22 or DS18B20 on the GPIO map.
namespace Sensor {

using ReadingCb = std::function<void(float celsius, float humidity, bool hasHumidity)>;

void begin(bool ledClockEnabled = true);  // reads config; optional LED sensor is isolated from core
void tick();           // reads at configured interval (blocking only during the read itself)
bool valid();          // at least one successful reading
bool isFresh();        // latest successful reading is within two configured intervals
float lastTemp();
float lastHumidity();
bool hasHumidity();
void onReading(ReadingCb cb);
bool ledThermalIsFresh();
bool ledThermalHasReading();
float ledThermalTemperature();
SensorType ledThermalType();

}  // namespace Sensor
