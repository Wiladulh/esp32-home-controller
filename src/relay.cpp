#include "relay.h"

#include <Preferences.h>
#include <atomic>
#include <stddef.h>
#include <string.h>
#include <time.h>
#include <driver/gpio.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>

#include "config.h"
#include "relay_policy.h"
#include "relay_state_logic.h"

namespace {
constexpr uint32_t DEBOUNCE_MS = 40;
constexpr time_t MIN_VALID_EPOCH = 1700000000;
constexpr uint32_t RELAY_STATE_MAGIC = 0x52535431UL;
constexpr uint16_t RELAY_STATE_VERSION = 1;
constexpr char RELAY_STATE_NAMESPACE[] = "relaystate";
constexpr char RELAY_STATE_KEY[] = "state";
constexpr UBaseType_t RELAY_COMMAND_QUEUE_LENGTH = 16;
constexpr uint8_t MAX_RELAY_COMMANDS_PER_TICK = 8;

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

struct RelayCommand {
  uint8_t index = 0;
  bool on = false;
};

struct PersistedRelayState {
  uint32_t magic = RELAY_STATE_MAGIC;
  uint32_t dayKey = 0;
  uint8_t stateMask = 0;
  uint8_t overrideMask = 0;
  uint16_t version = RELAY_STATE_VERSION;
  int64_t overrideAt[MAX_RELAYS]{};
  uint32_t checksum = 0;
};

static_assert(sizeof(PersistedRelayState) <= 128, "relay state blob unexpectedly large");

State st[MAX_RELAYS];
std::atomic<bool> relayEnabled[MAX_RELAYS]{};
Relay::ChangeCb changeCb;
SemaphoreHandle_t stateMutex = nullptr;
QueueHandle_t commandQueue = nullptr;
PersistedRelayState savedRelayState{};
bool savedRelayStateValid = false;
bool restorePending = false;
bool stateWritePending = false;
bool manualChangedThisBoot[MAX_RELAYS]{};
bool manualTimePending[MAX_RELAYS]{};
uint32_t statePersistRetryAtMs = 0;
uint32_t cutoffCheckedDayKey = 0;

uint32_t relayStateChecksum(const PersistedRelayState& value) {
  const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
  uint32_t hash = 2166136261UL;
  for (size_t i = 0; i < offsetof(PersistedRelayState, checksum); ++i) {
    hash ^= bytes[i];
    hash *= 16777619UL;
  }
  return hash;
}

bool validPersistedRelayState(const PersistedRelayState& value) {
  return value.magic == RELAY_STATE_MAGIC &&
         value.version == RELAY_STATE_VERSION &&
         value.overrideMask != 0 &&
         value.checksum == relayStateChecksum(value);
}

uint32_t localDayKey(const tm& local) {
  return static_cast<uint32_t>(local.tm_year + 1900) * 1000UL +
         static_cast<uint32_t>(local.tm_yday);
}

time_t lastDailyCutoff(const tm& local, int minuteOfDay) {
  tm cutoff = local;
  if (minuteOfDay < RelayStateLogic::RESTORE_CUTOFF_MINUTE) --cutoff.tm_mday;
  cutoff.tm_hour = 7;
  cutoff.tm_min = 0;
  cutoff.tm_sec = 0;
  cutoff.tm_isdst = -1;
  return mktime(&cutoff);
}

bool readPersistedRelayState(PersistedRelayState& output, bool& found) {
  found = false;
  Preferences prefs;
  if (!prefs.begin(RELAY_STATE_NAMESPACE, true)) return false;

  found = prefs.isKey(RELAY_STATE_KEY);
  bool valid = false;
  if (found && prefs.getBytesLength(RELAY_STATE_KEY) == sizeof(output)) {
    valid = prefs.getBytes(RELAY_STATE_KEY, &output, sizeof(output)) == sizeof(output) &&
            validPersistedRelayState(output);
  }
  prefs.end();
  return valid;
}

bool clearPersistedRelayState() {
  Preferences prefs;
  if (!prefs.begin(RELAY_STATE_NAMESPACE, false)) return false;
  const bool cleared = !prefs.isKey(RELAY_STATE_KEY) || prefs.remove(RELAY_STATE_KEY);
  prefs.end();
  return cleared;
}

bool writePersistedRelayState(PersistedRelayState& value) {
  if (value.overrideMask == 0) return clearPersistedRelayState();
  value.checksum = relayStateChecksum(value);

  Preferences prefs;
  if (!prefs.begin(RELAY_STATE_NAMESPACE, false)) return false;
  const size_t written = prefs.putBytes(RELAY_STATE_KEY, &value, sizeof(value));
  prefs.end();
  return written == sizeof(value);
}

PersistedRelayState makePersistedSnapshot(bool timeValid, const tm& local, time_t now) {
  PersistedRelayState snapshot{};
  // Until NTP validates the saved snapshot, preserve untouched relay records when
  // another relay is manually changed. Otherwise one early command would erase
  // the other relays' pending restore data.
  if (restorePending && savedRelayStateValid) snapshot = savedRelayState;
  if (timeValid) snapshot.dayKey = localDayKey(local);
  const int minuteOfDay = timeValid ? local.tm_hour * 60 + local.tm_min : -1;
  const time_t cutoffAt = timeValid ? lastDailyCutoff(local, minuteOfDay) : 0;
  for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
    const State& state = st[i];
    const uint8_t bit = static_cast<uint8_t>(1U << i);
    if (!state.enabled) {
      snapshot.overrideMask &= static_cast<uint8_t>(~bit);
      snapshot.stateMask &= static_cast<uint8_t>(~bit);
      snapshot.overrideAt[i] = 0;
      continue;
    }
    if (restorePending && savedRelayStateValid &&
        (savedRelayState.overrideMask & bit) != 0 && !manualChangedThisBoot[i]) {
      continue;  // retain this untouched relay's original persisted state
    }
    if (!state.manualOverride) continue;
    const time_t savedAt = timeValid
        ? (state.manualOverrideAt > 0 ? state.manualOverrideAt : now)
        : 0;
    if (timeValid && savedAt < cutoffAt) {
      snapshot.overrideMask &= static_cast<uint8_t>(~bit);
      snapshot.stateMask &= static_cast<uint8_t>(~bit);
      snapshot.overrideAt[i] = 0;
      continue;
    }
    snapshot.overrideMask |= bit;
    snapshot.stateMask &= static_cast<uint8_t>(~bit);
    if (state.on) snapshot.stateMask |= bit;
    snapshot.overrideAt[i] = static_cast<int64_t>(savedAt);
  }
  return snapshot;
}

void drive(State& state, bool on) {
  state.on = on;
  if (state.gpio < 0) return;
  const bool level = (on == state.activeHigh);
  digitalWrite(state.gpio, level ? HIGH : LOW);
}
}  // namespace

namespace Relay {

void begin() {
  stateMutex = xSemaphoreCreateMutex();
  if (!stateMutex) return;
  commandQueue = xQueueCreate(RELAY_COMMAND_QUEUE_LENGTH, sizeof(RelayCommand));
  if (!commandQueue) Serial.println("[relay] command queue unavailable; async relay commands will be rejected");

  PersistedRelayState loaded{};
  bool recordFound = false;
  const bool recordValid = readPersistedRelayState(loaded, recordFound);

  xSemaphoreTake(stateMutex, portMAX_DELAY);
  savedRelayState = loaded;
  savedRelayStateValid = recordValid;
  restorePending = recordValid;
  stateWritePending = recordFound && !recordValid;
  statePersistRetryAtMs = 0;
  cutoffCheckedDayKey = 0;

  const AppConfig& cfg = Config::ref();
  for (uint8_t i = 0; i < MAX_RELAYS; i++) {
    State& state = st[i];
    const RelayCfg& relay = cfg.relays[i];
    state = State{};
    state.enabled = relay.enabled;
    relayEnabled[i].store(state.enabled, std::memory_order_release);
    state.gpio = relay.enabled ? relay.gpio : -1;
    state.button = relay.enabled ? relay.buttonGpio : -1;
    state.activeHigh = relay.activeHigh;
    manualChangedThisBoot[i] = false;
    manualTimePending[i] = false;
    if (recordValid && state.enabled &&
        (loaded.overrideMask & static_cast<uint8_t>(1U << i)) != 0) {
      // Keep automation from overriding a persisted manual decision while NTP is
      // unavailable. The physical output remains OFF until the saved state is validated.
      state.manualOverride = true;
      state.manualOverrideAt = static_cast<time_t>(loaded.overrideAt[i]);
    }
    if (state.gpio >= 0) {
      const bool level = !state.activeHigh;
      // Preload the GPIO output latch before enabling output mode to avoid a relay pulse.
      gpio_set_level(static_cast<gpio_num_t>(state.gpio), level ? 1 : 0);
      pinMode(state.gpio, OUTPUT);
    }
    if (state.button >= 0) {
      pinMode(state.button, INPUT_PULLUP);
      state.lastRaw = digitalRead(state.button);
      state.stable = state.lastRaw;
    }
  }
  xSemaphoreGive(stateMutex);

  Serial.printf("[relay] initialized; saved manual state %s\n",
                recordValid ? "available for same-day restore" :
                (recordFound ? "invalid and scheduled for cleanup" : "not found"));
}

void tick() {
  if (!stateMutex) return;

  // Only this loop-owned path applies commands received from AsyncTCP/MQTT tasks.
  if (commandQueue) {
    RelayCommand command{};
    for (uint8_t count = 0; count < MAX_RELAY_COMMANDS_PER_TICK &&
         xQueueReceive(commandQueue, &command, 0) == pdTRUE; ++count) {
      if (!set(command.index, command.on)) {
        Serial.printf("[relay] queued command rejected for relay %u\\n", command.index + 1);
      }
    }
  }

  const uint32_t nowMs = millis();
  const time_t now = time(nullptr);
  tm local{};
  const bool timeValid = now >= MIN_VALID_EPOCH && localtime_r(&now, &local) != nullptr;
  const int minuteOfDay = timeValid ? local.tm_hour * 60 + local.tm_min : -1;
  const uint32_t dayKey = timeValid ? localDayKey(local) : 0;

  bool restored[MAX_RELAYS]{};
  ChangeCb restoreCallback;

  xSemaphoreTake(stateMutex, portMAX_DELAY);

  // A manual command issued before NTP is valid has no trustworthy wall-clock
  // timestamp. Once NTP becomes valid, use the first trusted time as its effective
  // timestamp so a command made during this boot is not immediately erased by the
  // first 07:00 check. This is necessarily an approximation: its actual time is
  // unknowable while the ESP32 has no valid clock.
  if (timeValid) {
    for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
      if (!manualTimePending[i]) continue;
      st[i].manualOverrideAt = now;
      manualTimePending[i] = false;
      stateWritePending = true;
      statePersistRetryAtMs = 0;
    }
  }

  if (timeValid && restorePending) {
    const uint8_t savedOverrideMask = savedRelayState.overrideMask;
    const time_t cutoffAt = lastDailyCutoff(local, minuteOfDay);
    bool expiredState = false;
    bool restoredAny = false;
    for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
      const uint8_t bit = static_cast<uint8_t>(1U << i);
      if ((savedRelayState.overrideMask & bit) == 0) continue;
      State& state = st[i];

      // A command made during this boot is newer than the persisted snapshot for
      // that relay. Keep the live state and restore the other relays independently.
      if (RelayStateLogic::shouldSkipPersistedRestore(true, manualChangedThisBoot[i])) {
        state.manualOverride = true;
        if (state.manualOverrideAt == 0) state.manualOverrideAt = now;
        stateWritePending = true;
        statePersistRetryAtMs = 0;
        continue;
      }

      const int64_t savedAt = savedRelayState.overrideAt[i];
      if (!state.enabled ||
          !RelayStateLogic::shouldRestore(savedRelayStateValid, savedAt, cutoffAt,
                                          now, true, minuteOfDay)) {
        state.manualOverride = false;
        state.manualOverrideAt = 0;
        expiredState = true;
        continue;
      }
      const bool wantedOn = (savedRelayState.stateMask & bit) != 0;
      restored[i] = state.on != wantedOn;
      drive(state, wantedOn);
      state.manualOverride = true;
      state.manualOverrideAt = static_cast<time_t>(savedAt);
      restoredAny = true;
    }
    restorePending = false;
    savedRelayStateValid = false;
    savedRelayState = PersistedRelayState{};
    for (uint8_t i = 0; i < MAX_RELAYS; ++i) manualChangedThisBoot[i] = false;

    if (expiredState || (!restoredAny && !stateWritePending)) {
      stateWritePending = true;
      statePersistRetryAtMs = 0;
    }
    if (restoredAny) {
      restoreCallback = changeCb;
      Serial.printf("[relay] restored valid manual state (mask=0x%02X)\n",
                    savedOverrideMask);
    } else {
      Serial.println("[relay] saved manual state expired or superseded; keeping safe output state");
    }
  }

  const bool clearAtDailyCutoff =
      timeValid && minuteOfDay >= RelayStateLogic::RESTORE_CUTOFF_MINUTE &&
      cutoffCheckedDayKey != dayKey;
  if (clearAtDailyCutoff) {
    cutoffCheckedDayKey = dayKey;
    restorePending = false;
    for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
      State& state = st[i];
      const time_t cutoffAt = lastDailyCutoff(local, minuteOfDay);
      if (RelayStateLogic::shouldKeepManualOverrideAtCutoff(
              state.manualOverride, state.manualOverrideAt, cutoffAt)) {
        continue;
      }
      state.manualOverride = false;
      state.manualOverrideAt = 0;
    }
    savedRelayStateValid = false;
    savedRelayState = PersistedRelayState{};
    // Persist the post-cutoff snapshot through the normal single-key putBytes path.
    // Do not remove the old blob first: if power fails, its timestamps still cause
    // the next boot to reject expired overrides, while valid post-cutoff overrides
    // remain recoverable until the replacement snapshot is committed.
    stateWritePending = true;
    statePersistRetryAtMs = 0;
  }
  xSemaphoreGive(stateMutex);

  if (restoreCallback) {
    for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
      if (restored[i]) restoreCallback(i, get(i));
    }
  }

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
        state.lastChangeMs = nowMs;
      }
      if (raw != state.stable && nowMs - state.lastChangeMs >= DEBOUNCE_MS) {
        state.stable = raw;
        if (state.stable == LOW) {
          bool logicalCurrent = state.on;
          const uint8_t relayBit = static_cast<uint8_t>(1U << i);
          if (restorePending && savedRelayStateValid &&
              (savedRelayState.overrideMask & relayBit) != 0 &&
              !manualChangedThisBoot[i]) {
            logicalCurrent = (savedRelayState.stateMask & relayBit) != 0;
          }
          newState = !logicalCurrent;
          state.manualOverride = true;
          state.manualOverrideAt = now >= MIN_VALID_EPOCH ? now : 0;
          manualTimePending[i] = now < MIN_VALID_EPOCH;
          manualChangedThisBoot[i] = restorePending;
          drive(state, newState);
          stateWritePending = true;
          statePersistRetryAtMs = 0;
          cb = changeCb;
          changed = true;
        }
      }
    }
    xSemaphoreGive(stateMutex);
    if (changed && cb) cb(i, newState);
  }

  PersistedRelayState snapshot{};
  bool writeSnapshot = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  if (stateWritePending &&
      (statePersistRetryAtMs == 0 ||
       static_cast<int32_t>(nowMs - statePersistRetryAtMs) >= 0)) {
    snapshot = makePersistedSnapshot(timeValid, local, now);
    stateWritePending = false;
    statePersistRetryAtMs = 0;
    writeSnapshot = true;
  }
  xSemaphoreGive(stateMutex);

  if (writeSnapshot) {
    const bool saved = writePersistedRelayState(snapshot);
    if (!saved) {
      Serial.println("[relay] NVS state write failed; retrying in 5 seconds");
      xSemaphoreTake(stateMutex, portMAX_DELAY);
      stateWritePending = true;
      statePersistRetryAtMs = millis() + 5000UL;
      xSemaphoreGive(stateMutex);
    } else if (snapshot.overrideMask != 0) {
      Serial.printf("[relay] manual state persisted (mask=0x%02X)\n", snapshot.overrideMask);
    } else {
      Serial.println("[relay] persisted manual state cleared");
    }
  }
}

bool requestSet(uint8_t index, bool on) {
  if (index >= MAX_RELAYS || !commandQueue ||
      !relayEnabled[index].load(std::memory_order_acquire)) return false;
  const RelayCommand command{index, on};
  return xQueueSend(commandQueue, &command, 0) == pdTRUE;
}

bool set(uint8_t index, bool on) {
  if (index >= MAX_RELAYS || !stateMutex) return false;
  ChangeCb cb;
  bool changed = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  if (st[index].enabled) {
    const time_t now = time(nullptr);
    st[index].manualOverride = true;
    st[index].manualOverrideAt = now >= MIN_VALID_EPOCH ? now : 0;
    manualTimePending[index] = now < MIN_VALID_EPOCH;
    manualChangedThisBoot[index] = restorePending;
    stateWritePending = true;
    statePersistRetryAtMs = 0;
    changed = st[index].on != on;
    if (changed) {
      drive(st[index], on);
      cb = changeCb;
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
    drive(st[index], on);
    cb = changeCb;
  } else if (enabled && overridden && current != on) {
    Serial.printf("[relay] automatic %s blocked for relay %u; manual override is active\n",
                  on ? "ON" : "OFF", index + 1);
  }
  xSemaphoreGive(stateMutex);
  if (changed && cb) cb(index, on);
  return enabled;
}

bool get(uint8_t index) {
  if (index >= MAX_RELAYS || !stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool value = st[index].on;
  xSemaphoreGive(stateMutex);
  return value;
}

bool isEnabled(uint8_t index) {
  if (index >= MAX_RELAYS) return false;
  return relayEnabled[index].load(std::memory_order_acquire);
}

bool manualOverrideActive(uint8_t index) {
  if (index >= MAX_RELAYS || !stateMutex) return false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool value = st[index].manualOverride;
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
