#pragma once
#include <Arduino.h>

// MQTT over WSS/WS/TCP using ESP-IDF esp_mqtt (bundled with Arduino-ESP32).
//
// Topics (prefix comes from WebUI, e.g. "set/set"; may be empty):
//   relay command + state: {prefix}/r1 .. {prefix}/r8, payload on | off (also 1 / 0)
//   fan command + state:   {prefix}/f1 .. {prefix}/f3, payload on | off; ON selects that speed
//   Legacy command aliases relay1..relay8 and fan1..fan3 remain accepted; state is published on rN/fN.
//   Device status:         {prefix}/status, retained online | offline (LWT)
//   Sensor values:         {prefix}/sensor/temp and /sensor/humidity, retained
//   sensor:   {prefix}/sensor/temp                retained, degrees C
//   sensor:   {prefix}/sensor/humidity            retained, % (DHT22 only)
//   status:   {prefix}/status                     retained, online | offline (LWT)
// One separator slash is inserted automatically after the configured prefix.
namespace Mqtt {

bool begin();                // true when initialized/started or intentionally disabled; false when startup must be retried
void stop();
bool connected();
bool subscriptionsReady();
uint16_t subscriptionsExpected();
uint16_t subscriptionsAcknowledged();
uint16_t subscriptionFailureCount();
void tick();  // retries pending state publications when the MQTT outbox has room
void publishRelay(uint8_t index, bool on);
void publishFan(uint8_t speed);
void publishSensor(float tempC, float humidity, bool hasHumidity);

}  // namespace Mqtt
