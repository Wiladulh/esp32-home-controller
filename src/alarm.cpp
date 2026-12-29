#include "alarm.h"

#include <Arduino.h>
#include <atomic>
#include <Preferences.h>
#include <cstring>
#include <time.h>

#include "config.h"
#include "gpio_map.h"
#include "alarm_logic.h"

namespace {
constexpr time_t MIN_VALID_EPOCH = 1700000000;
constexpr char ALARM_STATE_NAMESPACE[] = "alarmstate";
constexpr char ALARM_STATE_KEY[] = "lastday";

std::atomic<bool> ready{false};
std::atomic<bool> sounding{false};
std::atomic<bool> stopRequested{false};
bool phaseOn = false;
uint8_t gpio = 0;
BuzzerType buzzerType = BuzzerType::Active;
uint16_t toneHz = 2000;
bool activeHigh = true;
uint16_t durationSec = 30;
uint8_t pattern = 0;
uint32_t startedAtMs = 0;
uint32_t phaseAtMs = 0;
uint32_t melodyNoteAtMs = 0;
uint8_t melodyNoteIndex = 0;
uint32_t lastTriggeredDay = 0;
uint32_t lastAttemptDay = 0;

uint32_t dayKey(const tm& local) {
  return static_cast<uint32_t>(local.tm_year + 1900) * 1000UL +
         static_cast<uint32_t>(local.tm_yday) + 1UL;
}

bool validTime(const char* value, int& minuteOfDay) {
  if (!value || strlen(value) != 5 || value[2] != ':') return false;
  if (value[0] < '0' || value[0] > '2' || value[1] < '0' || value[1] > '9' ||
      value[3] < '0' || value[3] > '5' || value[4] < '0' || value[4] > '9') return false;
  const int hour = (value[0] - '0') * 10 + value[1] - '0';
  if (hour >= 24) return false;
  minuteOfDay = hour * 60 + (value[3] - '0') * 10 + value[4] - '0';
  return true;
}

void loadLastTriggeredDay() {
  Preferences prefs;
  if (!prefs.begin(ALARM_STATE_NAMESPACE, true)) return;
  lastTriggeredDay = prefs.getUInt(ALARM_STATE_KEY, 0);
  prefs.end();
}

void clearLastTriggeredDay() {
  lastAttemptDay = 0;
  Preferences prefs;
  if (!prefs.begin(ALARM_STATE_NAMESPACE, false)) return;
  prefs.remove(ALARM_STATE_KEY);
  prefs.end();
  lastTriggeredDay = 0;
}

bool saveLastTriggeredDay(uint32_t value) {
  Preferences prefs;
  if (!prefs.begin(ALARM_STATE_NAMESPACE, false)) return false;
  const size_t written = prefs.putUInt(ALARM_STATE_KEY, value);
  prefs.end();
  return written == sizeof(uint32_t);
}

void drive(bool on) {
  if (!ready.load(std::memory_order_acquire)) return;
  if (buzzerType == BuzzerType::Passive) {
    ledcWriteTone(gpio, on ? toneHz : 0);
  } else {
    digitalWrite(gpio, (on == activeHigh) ? HIGH : LOW);
  }
}

void driveTone(uint16_t frequencyHz) {
  if (ready.load(std::memory_order_acquire) && buzzerType == BuzzerType::Passive) {
    ledcWriteTone(gpio, frequencyHz);
  }
}

void stopAlarmNow() {
  if (ready.load(std::memory_order_acquire)) drive(false);
  sounding.store(false, std::memory_order_release);
  phaseOn = false;
}

void startAlarm(uint32_t nowMs) {
  sounding = true;
  phaseOn = true;
  startedAtMs = nowMs;
  phaseAtMs = nowMs;
  melodyNoteAtMs = nowMs;
  melodyNoteIndex = 0;
  if (pattern == static_cast<uint8_t>(AlarmPattern::Retro8Bit) &&
      buzzerType == BuzzerType::Passive) {
    driveTone(AlarmLogic::retroMelodyNote(melodyNoteIndex).frequencyHz);
  } else {
    drive(true);
  }
  Serial.println("[alarm] local alarm started");
}
}  // namespace

namespace Alarm {

bool begin() {
  ready = false;
  sounding = false;
  phaseOn = false;
  const AlarmCfg& cfg = Config::ref().alarm;
  if (!cfg.enabled) {
    Serial.println("[alarm] disabled");
    return true;
  }
  if (cfg.gpio < 0 || !GpioMap::isAllowed(cfg.gpio)) {
    Serial.println("[alarm] invalid buzzer GPIO; alarm remains disabled");
    return false;
  }

  gpio = static_cast<uint8_t>(cfg.gpio);
  buzzerType = cfg.buzzerType;
  toneHz = cfg.toneHz;
  activeHigh = cfg.activeHigh;
  durationSec = cfg.durationSec;
  pattern = static_cast<uint8_t>(cfg.pattern);

  pinMode(gpio, OUTPUT);
  digitalWrite(gpio, activeHigh ? LOW : HIGH);
  if (buzzerType == BuzzerType::Passive && !ledcAttach(gpio, toneHz, 10)) {
    Serial.printf("[alarm] LEDC attach failed on GPIO %u; alarm remains disabled\n", gpio);
    pinMode(gpio, INPUT);
    return false;
  }
  ready = true;
  loadLastTriggeredDay();
  Serial.printf("[alarm] ready gpio=%u type=%s time=%s days=0x%02X duration=%u s tone=%u Hz\n",
                gpio, buzzerType == BuzzerType::Passive ? "passive" : "active",
                cfg.time, cfg.daysMask, durationSec, toneHz);
  return true;
}

void tick() {
  if (!ready.load(std::memory_order_acquire)) return;
  const uint32_t nowMs = millis();
  if (stopRequested.exchange(false, std::memory_order_acq_rel)) {
    stopAlarmNow();
    Serial.println("[alarm] stopped from WebUI");
    return;
  }

  if (sounding.load(std::memory_order_acquire)) {
    if (nowMs - startedAtMs >= static_cast<uint32_t>(durationSec) * 1000UL) {
      stopAlarmNow();
      Serial.println("[alarm] duration complete");
      return;
    }
    if (pattern == static_cast<uint8_t>(AlarmPattern::Retro8Bit) &&
        buzzerType == BuzzerType::Passive) {
      const AlarmLogic::MelodyNote& note = AlarmLogic::retroMelodyNote(melodyNoteIndex);
      if (nowMs - melodyNoteAtMs >= note.durationMs) {
        melodyNoteAtMs = nowMs;
        melodyNoteIndex = static_cast<uint8_t>((melodyNoteIndex + 1) %
                                               AlarmLogic::RETRO_MELODY_COUNT);
        driveTone(AlarmLogic::retroMelodyNote(melodyNoteIndex).frequencyHz);
      }
    } else if (nowMs - phaseAtMs >= AlarmLogic::phaseDurationMs(pattern, phaseOn)) {
      phaseAtMs = nowMs;
      phaseOn = !phaseOn;
      drive(phaseOn);
    }
    return;
  }

  const time_t epoch = time(nullptr);
  if (epoch < MIN_VALID_EPOCH) return;
  tm local{};
  if (!localtime_r(&epoch, &local)) return;

  const AlarmCfg& cfg = Config::ref().alarm;
  int targetMinute = 0;
  if (!validTime(cfg.time, targetMinute)) return;
  const int minuteOfDay = local.tm_hour * 60 + local.tm_min;
  const uint32_t today = dayKey(local);
  if (!AlarmLogic::matchesMinute(minuteOfDay, targetMinute, cfg.daysMask, local.tm_wday) ||
      !AlarmLogic::shouldTriggerToday(today, lastTriggeredDay) ||
      today == lastAttemptDay) return;

  // One NVS attempt per scheduled day prevents a failed write from hammering flash
  // and serial output on every 5 ms loop iteration during the scheduled minute.
  lastAttemptDay = today;
  // Commit the day before sounding, so a reboot during the alarm does not replay it. If the save
  // fails, the alarm still sounds: a missed wake alarm is worse than a possible repeat after a reboot.
  if (!saveLastTriggeredDay(today)) {
    Serial.println("[alarm] cannot persist trigger day; alarm sounds, but may repeat after a reboot");
  }
  lastTriggeredDay = today;
  startAlarm(nowMs);
}

void stop() {
  stopRequested.store(true, std::memory_order_release);
}

bool active() { return sounding.load(std::memory_order_acquire); }
bool enabled() { return ready.load(std::memory_order_acquire); }

void resetHistory() { clearLastTriggeredDay(); }

}  // namespace Alarm
