#include "schedule.h"
#include "config.h"
#include "presence.h"
#include "relay.h"
#include "schedule_logic.h"

namespace {
ScheduleLogic::State states[MAX_RELAYS];
bool initialized = false;
}

namespace Schedule {
void begin() {
  for (uint8_t i = 0; i < MAX_RELAYS; ++i) {
    states[i] = ScheduleLogic::State{};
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

    // Re-assert the current automatic target every loop. Relay::setAutomatic
    // only drives on a real state change; this also hands control back immediately
    // after the daily manual-override cutoff.
    const bool before = Relay::get(i);
    Relay::setAutomatic(i, result.automaticOn);
    const bool after = Relay::get(i);
    if (before != after) {
      Serial.printf("[schedule] relay %u -> %s (schedule=%s, presence=%s)\\n",
                    i + 1, after ? "ON" : "OFF",
                    result.scheduled ? "active" : "inactive",
                    result.presence ? "active" : "inactive");
    }
  }
}
}
