#include "relay.h"
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <Preferences.h>
#include "config.h"
#include "relay_policy.h"
#include <time.h>
#include <driver/gpio.h>

namespace {
constexpr uint32_t DEBOUNCE_MS = 40;

struct State {
  bool on = false;
  bool enabled = false;
  bool manualOverride = false;
  time_t manualOverrideAt = 0;
  int8_t gpio = -1;
  int8_t button = -1;
  bool activeHigh = true;
  bool lastRaw = true;
  bool stable = true;
  uint32_t lastChangeMs = 0;
};

State st[MAX_RELAYS];
Relay::ChangeCb changeCb;
SemaphoreHandle_t stateMutex = nullptr;
Preferences statePrefs;
bool statePrefsReady = false;

void persistState(uint8_t index, const State& state) {
  if (!statePrefsReady || index >= MAX_RELAYS || state.gpio < 0) return;
  char stateKey[4];
  char gpioKey[4];
  snprintf(stateKey, sizeof(stateKey), "s%u", index);
  snprintf(gpioKey, sizeof(gpioKey), "g%u", index);
  char manualKey[4];
  snprintf(manualKey, sizeof(manualKey), "m%u", index);
  statePrefs.putChar(gpioKey, state.gpio);
  statePrefs.putBool(stateKey, state.on);
  statePrefs.putBool(manualKey, state.manualOverride);
}

void drive(uint8_t index, State& s, bool on) {
  const bool changed = s.on != on;
  s.on = on;
  if (s.gpio < 0) return;
  const bool level = (on == s.activeHigh);
  digitalWrite(s.gpio, level ? HIGH : LOW);
  if (changed) persistState(index, s);
}
}  // namespace

namespace Relay {

void begin() {
  stateMutex = xSemaphoreCreateMutex();
  if (!stateMutex) return;
  statePrefsReady = statePrefs.begin("relaystate", false);
  if (!statePrefsReady) Serial.println("[relay] NVS state namespace unavailable; relay state will not persist");
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const AppConfig& cfg = Config::ref();
  for (uint8_t i = 0; i < MAX_RELAYS; i++) {
    State& s = st[i];
    const RelayCfg& r = cfg.relays[i];
    s = State{};
    s.enabled = r.enabled;
    s.gpio = r.enabled ? r.gpio : -1;
    s.button = r.enabled ? r.buttonGpio : -1;
    s.activeHigh = r.activeHigh;
    bool restoreOn = false;
    if (statePrefsReady && s.gpio >= 0) {
      char stateKey[4];
      char gpioKey[4];
      char manualKey[4];
      snprintf(stateKey, sizeof(stateKey), "s%u", i);
      snprintf(gpioKey, sizeof(gpioKey), "g%u", i);
      snprintf(manualKey, sizeof(manualKey), "m%u", i);
      const bool mappingMatches = statePrefs.getChar(gpioKey, -2) == s.gpio;
      if (mappingMatches) {
        restoreOn = statePrefs.getBool(stateKey, false);
        s.manualOverride = statePrefs.getBool(manualKey, false);
      }
    }
    if (s.gpio >= 0) {
      const bool level = (restoreOn == s.activeHigh);
      // Preload the GPIO output latch before enabling output mode. This avoids
      // both Arduino's digitalWrite-before-pinMode warning and an active-low
      // relay pulse while the pin changes from input to output.
      gpio_set_level(static_cast<gpio_num_t>(s.gpio), level ? 1 : 0);
      pinMode(s.gpio, OUTPUT);
      s.on = restoreOn;
      if (restoreOn) Serial.printf("[relay] restored relay %u ON on GPIO %d\n", i + 1, s.gpio);
    }
    if (s.button >= 0) {
      pinMode(s.button, INPUT_PULLUP);
      s.lastRaw = digitalRead(s.button);
      s.stable = s.lastRaw;
    }
  }
  xSemaphoreGive(stateMutex);
}

void tick() {
  if (!stateMutex) return;
  const uint32_t now = millis();
  for (uint8_t i = 0; i < MAX_RELAYS; i++) {
    ChangeCb cb;
    bool changed = false;
    bool newState = false;
    xSemaphoreTake(stateMutex, portMAX_DELAY);
    State& state = st[i];
    if (state.enabled && state.button >= 0) {
      const bool raw = digitalRead(state.button);
      if (raw != state.lastRaw) {
        state.lastRaw = raw;
        state.lastChangeMs = now;
      }
      if (raw != state.stable && now - state.lastChangeMs >= DEBOUNCE_MS) {
        state.stable = raw;
        if (state.stable == LOW) {
          newState = !state.on;
          state.manualOverride = true;
          state.manualOverrideAt = time(nullptr);
          drive(i, state, newState);
          cb = changeCb;
          changed = true;
        }
      }
    }
    xSemaphoreGive(stateMutex);
    if (changed && cb) cb(i, newState);
  }
}

bool set(uint8_t index, bool on) {
  if (index >= MAX_RELAYS || !stateMutex) return false;
  ChangeCb cb;
  bool changed = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  if (st[index].enabled) {
    st[index].manualOverride = true;
    st[index].manualOverrideAt = time(nullptr);
    changed = st[index].on != on;
    if (changed) {
      drive(index, st[index], on);
      cb = changeCb;
    } else {
      persistState(index, st[index]);
    }
  }
  const bool enabled = st[index].enabled;
  xSemaphoreGive(stateMutex);
  if (changed && cb) cb(index, on);
  return enabled;
}

bool setAutomatic(uint8_t index, bool on) {
  if (index >= MAX_RELAYS || !stateMutex) return false;
  ChangeCb cb;
  bool changed = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool enabled = st[index].enabled;
  const bool current = st[index].on;
  const bool overridden = st[index].manualOverride;
  changed = RelayPolicy::shouldApplyAutomatic(enabled, overridden, current, on);
  if (changed) {
    drive(index, st[index], on);
    cb = changeCb;
  } else if (enabled && overridden && current != on) {
    Serial.printf("[relay] automatic %s blocked for relay %u; manual override is active\n",
                  on ? "ON" : "OFF", index + 1);
  }
  xSemaphoreGive(stateMutex);
  if (changed && cb) cb(index, on);
  return enabled;
}

void clearManualOverrideAtBoundary(uint8_t index, time_t boundary) {
  if (index >= MAX_RELAYS || !stateMutex) return;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  State& state = st[index];
  if (RelayPolicy::shouldClearManualOverride(state.manualOverride,
                                             state.manualOverrideAt, boundary)) {
    state.manualOverride = false;
    state.manualOverrideAt = 0;
    persistState(index, state);
  }
  xSemaphoreGive(stateMutex);
}

bool get(uint8_t index) {
  if (index >= MAX_RELAYS || !stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool value = st[index].on;
  xSemaphoreGive(stateMutex);
  return value;
}

bool isEnabled(uint8_t index) {
  if (index >= MAX_RELAYS || !stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool value = st[index].enabled;
  xSemaphoreGive(stateMutex);
  return value;
}

void onChange(ChangeCb cb) {
  if (!stateMutex) return;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  changeCb = cb;
  xSemaphoreGive(stateMutex);
}

void allOff() {
  for (uint8_t i = 0; i < MAX_RELAYS; i++) set(i, false);
}

}  // namespace Relay
