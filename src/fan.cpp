#include "fan.h"
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <Preferences.h>
#include <driver/gpio.h>
#include "config.h"

namespace {
constexpr uint32_t TRANSITION_MS = 500;  // dead time between relays

bool enabled = false;
uint8_t speed = 0;
uint8_t maxSpd = 3;
int8_t pins[FAN_MAX_SPEEDS] = {-1, -1, -1};
bool activeHigh = true;
bool manualOverrideActive = false;

bool pendingActive = false;
uint8_t pendingSpeed = 0;
uint32_t pendingAtMs = 0;

Fan::ChangeCb changeCb;
SemaphoreHandle_t stateMutex = nullptr;
Preferences statePrefs;
bool statePrefsReady = false;

void persistSpeed(uint8_t target) {
  if (!statePrefsReady) return;
  statePrefs.putUChar("speed", target);
  statePrefs.putBool("manual", manualOverrideActive);
  statePrefs.putUChar("max", maxSpd);
  for (uint8_t i = 0; i < FAN_MAX_SPEEDS; ++i) {
    char key[4];
    snprintf(key, sizeof(key), "g%u", i + 1);
    statePrefs.putChar(key, pins[i]);
  }
}

void writeRelay(uint8_t s, bool on) {  // s = 1..maxSpd
  int8_t p = pins[s - 1];
  if (p < 0) return;
  digitalWrite(p, (on == activeHigh) ? HIGH : LOW);
}

void allSpeedOff() {
  for (uint8_t s = 1; s <= maxSpd; s++) writeRelay(s, false);
}

bool scheduleSpeedLocked(uint8_t target, Fan::ChangeCb& cb, bool& notify) {
  if (!enabled || target > maxSpd) return false;
  if (target == speed && !pendingActive) return true;
  allSpeedOff();
  speed = 0;
  pendingSpeed = target;
  pendingActive = target != 0;
  pendingAtMs = millis();
  persistSpeed(target);
  if (target == 0) {
    cb = changeCb;
    notify = true;
  }
  return true;
}
}  // namespace

namespace Fan {

void begin() {
  stateMutex = xSemaphoreCreateMutex();
  if (!stateMutex) return;
  statePrefsReady = statePrefs.begin("fanstate", false);
  if (!statePrefsReady) Serial.println("[fan] NVS state namespace unavailable; fan state will not persist");
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const AppConfig& cfg = Config::ref();
  const FanCfg& f = cfg.fan;
  enabled = f.enabled;
  maxSpd = f.maxSpeed;
  activeHigh = f.activeHigh;
  bool mappingMatches = statePrefsReady && enabled &&
                        statePrefs.getUChar("max", 0) == maxSpd;
  for (uint8_t i = 0; i < FAN_MAX_SPEEDS; i++) {
    pins[i] = enabled ? f.speedGpio[i] : -1;
    char key[4];
    snprintf(key, sizeof(key), "g%u", i + 1);
    if (mappingMatches && statePrefs.getChar(key, -2) != pins[i]) mappingMatches = false;
    if (pins[i] >= 0) {
      // Preload the OFF level before enabling output mode to avoid a startup
      // pulse, especially for active-low fan relay boards.
      gpio_set_level(static_cast<gpio_num_t>(pins[i]), activeHigh ? 0 : 1);
      pinMode(pins[i], OUTPUT);
    }
  }
  const uint8_t savedSpeed = mappingMatches ? statePrefs.getUChar("speed", 0) : 0;
  speed = 0;
  pendingActive = savedSpeed > 0 && savedSpeed <= maxSpd;
  pendingSpeed = pendingActive ? savedSpeed : 0;
  pendingAtMs = millis();
  manualOverrideActive = pendingActive && statePrefsReady && statePrefs.getBool("manual", false);
  if (pendingActive) {
    Serial.printf("[fan] restoring speed %u after %u ms break-before-make delay\n",
                  pendingSpeed, TRANSITION_MS);
  }
  xSemaphoreGive(stateMutex);
}

void tick() {
  if (!stateMutex) return;
  ChangeCb cb;
  uint8_t completedSpeed = 0;
  bool changed = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  if (pendingActive && millis() - pendingAtMs >= TRANSITION_MS) {
    pendingActive = false;
    if (pendingSpeed > 0) writeRelay(pendingSpeed, true);
    speed = pendingSpeed;
    completedSpeed = speed;
    cb = changeCb;
    changed = true;
  }
  xSemaphoreGive(stateMutex);
  if (changed && cb) cb(completedSpeed);
}

bool setSpeed(uint8_t target) {
  if (!stateMutex) return false;
  ChangeCb cb;
  bool notify = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool accepted = scheduleSpeedLocked(target, cb, notify);
  if (accepted) {
    manualOverrideActive = true;
    persistSpeed(pendingActive ? pendingSpeed : speed);
  }
  xSemaphoreGive(stateMutex);
  if (notify && cb) cb(0);
  return accepted;
}

bool setSpeedIfCurrent(uint8_t expectedSpeed, uint8_t targetSpeed) {
  if (!stateMutex) return false;
  ChangeCb cb;
  bool notify = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const uint8_t current = pendingActive ? pendingSpeed : speed;
  const bool accepted = current == expectedSpeed &&
                        scheduleSpeedLocked(targetSpeed, cb, notify);
  if (accepted) {
    manualOverrideActive = true;
    persistSpeed(pendingActive ? pendingSpeed : speed);
  }
  xSemaphoreGive(stateMutex);
  if (notify && cb) cb(0);
  return accepted;
}

uint8_t getSpeed() {
  if (!stateMutex) return 0;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const uint8_t value = speed;
  xSemaphoreGive(stateMutex);
  return value;
}
uint8_t getCommandedSpeed() {
  if (!stateMutex) return 0;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const uint8_t value = pendingActive ? pendingSpeed : speed;
  xSemaphoreGive(stateMutex);
  return value;
}
bool isTransitioning() {
  if (!stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool value = pendingActive;
  xSemaphoreGive(stateMutex);
  return value;
}
bool manualOverride() {
  if (!stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool value = manualOverrideActive;
  xSemaphoreGive(stateMutex);
  return value;
}
bool resumeAuto() {
  if (!stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool accepted = enabled;
  if (accepted) {
    manualOverrideActive = false;
    persistSpeed(pendingActive ? pendingSpeed : speed);
  }
  xSemaphoreGive(stateMutex);
  return accepted;
}
bool setAutoSpeedStep(uint8_t target) {
  if (!stateMutex) return false;
  ChangeCb cb;
  bool notify = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool adjacent = target <= maxSpd &&
                        (target > speed ? target - speed == 1 :
                         speed > target ? speed - target == 1 : true);
  const bool accepted = enabled && !manualOverrideActive && !pendingActive && adjacent &&
                        scheduleSpeedLocked(target, cb, notify);
  xSemaphoreGive(stateMutex);
  if (notify && cb) cb(0);
  return accepted;
}
uint8_t maxSpeed() {
  if (!stateMutex) return 0;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const uint8_t value = maxSpd;
  xSemaphoreGive(stateMutex);
  return value;
}
bool isEnabled() {
  if (!stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool value = enabled;
  xSemaphoreGive(stateMutex);
  return value;
}
void onChange(ChangeCb cb) {
  if (!stateMutex) return;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  changeCb = cb;
  xSemaphoreGive(stateMutex);
}

void handleClicks(uint8_t clicks) {
  if (!stateMutex) return;
  ChangeCb cb;
  bool notify = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  uint8_t target = 0;
  bool shouldChange = false;
  if (enabled && clicks == 1) {
    target = (speed > 0 || pendingActive) ? 0 : 1;
    shouldChange = true;
  } else if (enabled && clicks == 2) {
    const uint8_t current = pendingActive ? pendingSpeed : speed;
    if (current > 0) {
      target = current >= maxSpd ? 1 : current + 1;
      shouldChange = true;
    }
  }
  if (shouldChange && scheduleSpeedLocked(target, cb, notify)) {
    manualOverrideActive = true;
    persistSpeed(pendingActive ? pendingSpeed : speed);
  }
  xSemaphoreGive(stateMutex);
  if (notify && cb) cb(0);
}

}  // namespace Fan
