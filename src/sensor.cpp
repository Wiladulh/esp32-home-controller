#include "sensor.h"
#include <algorithm>
#include <math.h>
#include <new>
#include <DHT.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "config.h"
#include "ntc_logic.h"

namespace {
SensorType type = SensorType::None;
int8_t pin = -1;
constexpr uint32_t DHT11_UPDATE_INTERVAL_MS = 5000;
uint32_t intervalMs = 30000;
uint32_t lastReadMs = 0;
uint32_t lastSuccessMs = 0;
bool lastReadOk = false;
bool haveReading = false;
float tempC = 0;
float hum = 0;
bool humOk = false;
Sensor::ReadingCb readingCb;
DHT* dht = nullptr;
OneWire* oneWire = nullptr;
DallasTemperature* ds = nullptr;
SemaphoreHandle_t stateMutex = nullptr;

SensorType ledType = SensorType::None;
bool ledAliasesRoom = false;
int8_t ledPin = -1;
uint32_t ledIntervalMs = 10000;
uint32_t ledLastReadMs = 0;
uint32_t ledLastSuccessMs = 0;
bool ledLastReadOk = false;
bool ledHaveReading = false;
float ledTempC = 0;
DHT* ledDht = nullptr;
OneWire* ledOneWire = nullptr;
DallasTemperature* ledDs = nullptr;
SensorCfg roomSensorCfg;
SensorCfg ledSensorCfg;

// A DS18B20 conversion takes about 750 ms at 12-bit. It is started in one tick and read
// in a later tick, so loop() never waits on the bus.
constexpr uint32_t DS_CONVERSION_MS = 750;
constexpr float DS_POWER_ON_C = 85.0f;  // value reported before the first conversion

struct DsWait {
  bool pending = false;
  uint32_t requestedMs = 0;
};
DsWait roomDsWait;
DsWait ledDsWait;

enum class ReadState : uint8_t { Ok, Fail, Pending };

ReadState readDs(DallasTemperature* dsSensor, DsWait& wait, float& temperature) {
  if (!wait.pending) {
    dsSensor->requestTemperatures();  // waitForConversion is off, so this returns at once
    wait.pending = true;
    wait.requestedMs = millis();
    return ReadState::Pending;
  }
  if (millis() - wait.requestedMs < DS_CONVERSION_MS) return ReadState::Pending;
  wait.pending = false;
  temperature = dsSensor->getTempCByIndex(0);
  if (temperature == DEVICE_DISCONNECTED_C || !isfinite(temperature)) return ReadState::Fail;
  if (fabsf(temperature - DS_POWER_ON_C) < 0.05f) return ReadState::Fail;
  return ReadState::Ok;
}

ReadState readSensor(const SensorCfg& sensorCfg, DHT* dhtSensor, DallasTemperature* dsSensor,
                     DsWait& dsWait, float& temperature, float& humidity, bool& hasHumidity) {
  const SensorType sensorType = sensorCfg.type;
  hasHumidity = false;
  if ((sensorType == SensorType::Dht22 || sensorType == SensorType::Dht11) && dhtSensor) {
    temperature = dhtSensor->readTemperature();
    humidity = dhtSensor->readHumidity();
    if (isnan(temperature) || isnan(humidity)) return ReadState::Fail;
    hasHumidity = true;
    return ReadState::Ok;
  }
  if (sensorType == SensorType::Ds18b20 && dsSensor) {
    return readDs(dsSensor, dsWait, temperature);
  }
  if (sensorType == SensorType::Ntc && sensorCfg.gpio >= 0) {
    analogSetPinAttenuation((uint8_t)sensorCfg.gpio, ADC_11db);
    uint32_t totalMv = 0;
    constexpr uint8_t SAMPLE_COUNT = 16;
    for (uint8_t i = 0; i < SAMPLE_COUNT; ++i) {
      totalMv += analogReadMilliVolts((uint8_t)sensorCfg.gpio);
      delay(2);
    }
    const double measuredMv = (double)totalMv / SAMPLE_COUNT;
    double resistance = 0.0;
    double nextTemperature = 0.0;
    if (!NtcLogic::resistanceFromDivider(measuredMv, 3300.0, sensorCfg.ntcSeriesOhms, resistance) ||
        !NtcLogic::temperatureC(resistance, sensorCfg.ntcNominalOhms, sensorCfg.ntcBeta,
                                sensorCfg.ntcReferenceC, nextTemperature)) return ReadState::Fail;
    temperature = (float)nextTemperature;
    return ReadState::Ok;
  }
  return ReadState::Fail;
}
}  // namespace

namespace Sensor {

void begin(bool ledClockEnabled) {
  stateMutex = xSemaphoreCreateMutex();
  if (!stateMutex) return;
  const AppConfig& cfg = Config::ref();
  const SensorCfg& c = cfg.sensor;
  roomSensorCfg = c;
  ledSensorCfg = cfg.ledThermalSensor;
  type = c.type;
  pin = c.gpio;
  const uint32_t configuredIntervalMs =
      (uint32_t)std::max<uint16_t>(c.intervalSec, (uint16_t)5) * 1000UL;
  intervalMs = type == SensorType::Dht11 ? DHT11_UPDATE_INTERVAL_MS : configuredIntervalMs;
  haveReading = false;
  lastReadMs = 0;
  lastSuccessMs = 0;
  lastReadOk = false;

  if ((type == SensorType::Dht22 || type == SensorType::Dht11) && pin >= 0) {
    dht = new (std::nothrow) DHT(pin, type == SensorType::Dht11 ? DHT11 : DHT22);
    if (dht) dht->begin();
  } else if (type == SensorType::Ds18b20 && pin >= 0) {
    oneWire = new (std::nothrow) OneWire(pin);
    if (oneWire) {
      ds = new (std::nothrow) DallasTemperature(oneWire);
      if (ds) {
        ds->begin();
        ds->setWaitForConversion(false);
      }
    }
  }

  const SensorCfg& led = cfg.ledThermalSensor;
  ledType = ledClockEnabled ? led.type : SensorType::None;
  ledPin = ledClockEnabled ? led.gpio : -1;
  ledAliasesRoom = ledType != SensorType::None && ledType == type && ledPin == pin;
  const bool thermalProtection = ledClockEnabled && cfg.ledClock.thermalProtectionEnabled;
  const uint16_t configuredLedInterval = std::max<uint16_t>(led.intervalSec, (uint16_t)5);
  // Thermal protection must never inherit an hours-long telemetry interval.
  ledIntervalMs = (uint32_t)(thermalProtection
      ? std::min<uint16_t>(configuredLedInterval, (uint16_t)10)
      : configuredLedInterval) * 1000UL;
  if (ledAliasesRoom && thermalProtection) {
    intervalMs = std::min(intervalMs, ledIntervalMs);
  }
  ledHaveReading = false;
  ledLastReadMs = 0;
  ledLastSuccessMs = 0;
  ledLastReadOk = false;
  roomDsWait = DsWait{};
  ledDsWait = DsWait{};

  if (!ledAliasesRoom && (ledType == SensorType::Dht22 || ledType == SensorType::Dht11) && ledPin >= 0) {
    ledDht = new (std::nothrow) DHT(ledPin, ledType == SensorType::Dht11 ? DHT11 : DHT22);
    if (ledDht) ledDht->begin();
  } else if (!ledAliasesRoom && ledType == SensorType::Ds18b20 && ledPin >= 0) {
    ledOneWire = new (std::nothrow) OneWire(ledPin);
    if (ledOneWire) {
      ledDs = new (std::nothrow) DallasTemperature(ledOneWire);
      if (ledDs) {
        ledDs->begin();
        ledDs->setWaitForConversion(false);
      }
    }
  }
}

void tick() {
  const uint32_t now = millis();
  // A DS18B20 read is due 750 ms after its conversion was started, not on the normal interval.
  const bool roomDue = roomDsWait.pending
      ? now - roomDsWait.requestedMs >= DS_CONVERSION_MS
      : ((!haveReading && (lastReadMs == 0 || now - lastReadMs >= 2000)) ||
         (haveReading && now - lastReadMs >= intervalMs));
  if (type != SensorType::None && pin >= 0 && stateMutex && roomDue) {
    lastReadMs = now;
    float nextTemp = 0, nextHumidity = 0;
    bool nextHasHumidity = false;
    const ReadState state =
        readSensor(roomSensorCfg, dht, ds, roomDsWait, nextTemp, nextHumidity, nextHasHumidity);
    if (state == ReadState::Ok) {
      ReadingCb cb;
      xSemaphoreTake(stateMutex, portMAX_DELAY);
      tempC = nextTemp;
      hum = nextHumidity;
      humOk = nextHasHumidity;
      lastSuccessMs = now;
      lastReadOk = true;
      haveReading = true;
      cb = readingCb;
      xSemaphoreGive(stateMutex);
      if (cb) cb(nextTemp, nextHumidity, nextHasHumidity);
    } else if (state == ReadState::Fail) {
      // Only a failed read marks the sensor stale. A pending DS18B20 conversion keeps the last
      // good reading valid, so the fan logic does not see a false outage every interval.
      xSemaphoreTake(stateMutex, portMAX_DELAY);
      lastReadOk = false;
      xSemaphoreGive(stateMutex);
    }
  }

  bool readLedSensor = false;
  if (!ledAliasesRoom && ledType != SensorType::None && ledPin >= 0 && stateMutex) {
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    const bool ledDue = ledDsWait.pending
        ? now - ledDsWait.requestedMs >= DS_CONVERSION_MS
        : ((!ledHaveReading && (ledLastReadMs == 0 || now - ledLastReadMs >= 2000)) ||
           (ledHaveReading && now - ledLastReadMs >= ledIntervalMs));
    if (ledDue) {
      ledLastReadMs = now;
      readLedSensor = true;
    }
    xSemaphoreGive(stateMutex);
  }
  if (readLedSensor) {
    float nextTemp = 0, nextHumidity = 0;
    bool nextHasHumidity = false;
    const ReadState state = readSensor(ledSensorCfg, ledDht, ledDs, ledDsWait, nextTemp,
                                       nextHumidity, nextHasHumidity);
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    if (state == ReadState::Ok) {
      ledTempC = nextTemp;
      ledLastSuccessMs = now;
      ledLastReadOk = true;
      ledHaveReading = true;
    } else if (state == ReadState::Fail) {
      ledLastReadOk = false;
    }
    xSemaphoreGive(stateMutex);
  }
}

bool valid() {
  if (!stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool value = haveReading;
  xSemaphoreGive(stateMutex);
  return value;
}
bool isFresh() {
  if (!stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const uint32_t maxAgeMs = std::max<uint32_t>(intervalMs * 2UL, 10000UL);
  const bool value = haveReading && lastReadOk && millis() - lastSuccessMs <= maxAgeMs;
  xSemaphoreGive(stateMutex);
  return value;
}
float lastTemp() {
  if (!stateMutex) return 0;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const float value = tempC;
  xSemaphoreGive(stateMutex);
  return value;
}
float lastHumidity() {
  if (!stateMutex) return 0;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const float value = hum;
  xSemaphoreGive(stateMutex);
  return value;
}
bool hasHumidity() {
  if (!stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool value = humOk;
  xSemaphoreGive(stateMutex);
  return value;
}
void onReading(ReadingCb cb) {
  if (!stateMutex) return;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  readingCb = cb;
  xSemaphoreGive(stateMutex);
}
bool ledThermalIsFresh() {
  if (ledAliasesRoom) return isFresh();
  if (!stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const uint32_t maxAgeMs = std::max<uint32_t>(ledIntervalMs * 2UL, 10000UL);
  const bool value = ledHaveReading && ledLastReadOk && millis() - ledLastSuccessMs <= maxAgeMs;
  xSemaphoreGive(stateMutex);
  return value;
}
bool ledThermalHasReading() {
  if (ledAliasesRoom) return valid();
  if (!stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool value = ledHaveReading;
  xSemaphoreGive(stateMutex);
  return value;
}
float ledThermalTemperature() {
  if (ledAliasesRoom) return lastTemp();
  if (!stateMutex) return 0;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const float value = ledTempC;
  xSemaphoreGive(stateMutex);
  return value;
}
SensorType ledThermalType() { return ledType; }

}  // namespace Sensor
