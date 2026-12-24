#include "schedule.h"
#include "config.h"
#include "presence.h"
#include "relay.h"
#include "schedule_logic.h"

namespace {
ScheduleLogic::State states[MAX_RELAYS];
bool previousManualOverride[MAX_RELAYS]{};
bool initialized = false;
}

namespace Schedule {
void begin() {
  for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
    states[i] = ScheduleLogic::State{};
    previousManualOverride[i] = Relay::manualOverrideActive(i);
  }
  initialized = true;
}

void tick() {
  if (!initialized) begin();

  const time_t now = time(nullptr);
  const AppConfig& cfg = Config::ref();

  for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
    const auto& relay = cfg.relays[i];
    if (!relay.enabled || (!relay.schedule.enabled && !relay.humanDetector.enabled)) continue;

    const bool presenceActive = relay.humanDetector.enabled && Presence::detected(i);
    const auto result = ScheduleLogic::evaluate(
        relay.schedule.enabled, relay.schedule.on, relay.schedule.off,
        relay.humanDetector.enabled, presenceActive, now, states[i]);

    const bool manualOverride = Relay::manualOverrideActive(i);
    const bool overrideReleased = previousManualOverride[i] && !manualOverride;
    previousManualOverride[i] = manualOverride;

    // Re-apply when the automation result changes or a daily cutoff releases
    // a manual override, without polling/locking the relay on every loop.
    if (result.shouldApply || overrideReleased) {
      const bool before = Relay::get(i);
      Relay::setAutomatic(i, result.automaticOn);
      const bool after = Relay::get(i);
      if (before != after) {
        Serial.printf("[schedule] relay %u -> %s (schedule=%s, presence=%s)\n",
                      i + 1, after ? "ON" : "OFF",
                      result.scheduled ? "active" : "inactive",
                      result.presence ? "active" : "inactive");
      }
    }
  }
}
}
