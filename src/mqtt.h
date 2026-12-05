#pragma once
#include <Arduino.h>

// MQTT over WSS/WS/TCP using ESP-IDF esp_mqtt (bundled with Arduino-ESP32).
//
// Topics (prefix comes from WebUI, e.g. "set/set"; may be empty):
//   relay command + state: {prefix}/r1 .. {prefix}/r8, payload on | off (also 1 / 0)
//   fan command + state:   {prefix}/f1 .. {prefix}/f3, payload on | off; ON selects that speed
//   Legacy command aliases relay1..relay8 and fan1..fan3 remain accepted; state is published on rN/fN.
//   Device status:         {prefix}/status, retained online | offline (LWT)
//   Sensor values:         {prefix}/sensor/temp and /sensor/humidity, QoS 1, retained
//   sensor/temp:            temperature in degrees C (DHT11/DHT22/DS18B20)
//   sensor/humidity:        relative humidity in percent (DHT11/DHT22 only)
//   status:   {prefix}/status                     retained, online | offline (LWT)
// One separator slash is inserted automatically after the configured prefix.
namespace Mqtt {

bool begin();                // true when initialized/started or intentionally disabled; false when startup must be retried
void stop();
bool connected();
void publishRelay(uint8_t index, bool on);
void publishFan(uint8_t speed);
void publishSensor(float tempC, float humidity, bool hasHumidity);

}  // namespace Mqtt
