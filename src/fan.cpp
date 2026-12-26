#include "fan.h"
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/queue.h>
#include <driver/gpio.h>
#include "config.h"

namespace {
constexpr uint32_t TRANSITION_MS = 500;  // dead time between relays
constexpr UBaseType_t FAN_COMMAND_QUEUE_LENGTH = 8;
constexpr uint8_t MAX_FAN_COMMANDS_PER_TICK = 4;

enum class FanCommandType : uint8_t { SetSpeed, SetSpeedIfCurrent, ResumeAuto };
struct FanCommand { FanCommandType type; uint8_t first; uint8_t second; };

bool enabled = false;
std::atomic<bool> fanEnabled{false};
uint8_t speed = 0;
uint8_t maxSpd = 3;
std::atomic<uint8_t> fanMaxSpeed{3};
int8_t pins[FAN_MAX_SPEEDS] = {-1, -1, -1};
bool activeHigh = true;
bool manualOverrideActive = false;
uint32_t manualSetAtMs = 0;
// A manual speed (MQTT, WebUI or iTag) holds for this long, then temperature control resumes.
constexpr uint32_t MANUAL_OVERRIDE_MS = 60UL * 60UL * 1000UL;

void markManual() {
  manualOverrideActive = true;
  manualSetAtMs = millis();
}

bool pendingActive = false;
uint8_t pendingSpeed = 0;
uint32_t pendingAtMs = 0;

Fan::ChangeCb changeCb;
SemaphoreHandle_t stateMutex = nullptr;
QueueHandle_t commandQueue = nullptr;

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
  commandQueue = xQueueCreate(FAN_COMMAND_QUEUE_LENGTH, sizeof(FanCommand));
  if (!commandQueue) Serial.println("[fan] command queue unavailable; async fan commands will be rejected");
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const AppConfig& cfg = Config::ref();
  const FanCfg& f = cfg.fan;
  enabled = f.enabled;
  maxSpd = f.maxSpeed;
  fanEnabled.store(enabled, std::memory_order_release);
  fanMaxSpeed.store(maxSpd, std::memory_order_release);
  activeHigh = f.activeHigh;
  for (uint8_t i = 0; i < FAN_MAX_SPEEDS; i++) {
    pins[i] = enabled ? f.speedGpio[i] : -1;
    if (pins[i] >= 0) {
      // Preload the OFF level before enabling output mode to avoid a startup
      // pulse, especially for active-low fan relay boards.
      gpio_set_level(static_cast<gpio_num_t>(pins[i]), activeHigh ? 0 : 1);
      pinMode(pins[i], OUTPUT);
    }
  }
  speed = 0;
  pendingActive = false;
  pendingSpeed = 0;
  pendingAtMs = millis();
  manualOverrideActive = false;
  manualSetAtMs = 0;
  xSemaphoreGive(stateMutex);
}

void tick() {
  if (!stateMutex) return;
  // WebUI/MQTT callbacks enqueue requests; only this loop-owned path touches fan GPIO.
  if (commandQueue) {
    FanCommand command{};
    for (uint8_t count = 0; count < MAX_FAN_COMMANDS_PER_TICK &&
         xQueueReceive(commandQueue, &command, 0) == pdTRUE; ++count) {
      switch (command.type) {
        case FanCommandType::SetSpeed: setSpeed(command.first); break;
        case FanCommandType::SetSpeedIfCurrent: setSpeedIfCurrent(command.first, command.second); break;
        case FanCommandType::ResumeAuto: resumeAuto(); break;
      }
    }
  }
  ChangeCb cb;
  uint8_t completedSpeed = 0;
  bool changed = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  if (manualOverrideActive && millis() - manualSetAtMs >= MANUAL_OVERRIDE_MS) {
    manualOverrideActive = false;
  }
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

bool requestSpeed(uint8_t target) {
  if (!commandQueue || !fanEnabled.load(std::memory_order_acquire) ||
      target > fanMaxSpeed.load(std::memory_order_acquire)) return false;
  const FanCommand command{FanCommandType::SetSpeed, target, 0};
  return xQueueSend(commandQueue, &command, 0) == pdTRUE;
}

bool requestSpeedIfCurrent(uint8_t expectedSpeed, uint8_t targetSpeed) {
  if (!commandQueue || !fanEnabled.load(std::memory_order_acquire) ||
      targetSpeed > fanMaxSpeed.load(std::memory_order_acquire)) return false;
  const FanCommand command{FanCommandType::SetSpeedIfCurrent, expectedSpeed, targetSpeed};
  return xQueueSend(commandQueue, &command, 0) == pdTRUE;
}

bool requestResumeAuto() {
  if (!commandQueue || !fanEnabled.load(std::memory_order_acquire)) return false;
  const FanCommand command{FanCommandType::ResumeAuto, 0, 0};
  return xQueueSend(commandQueue, &command, 0) == pdTRUE;
}

bool setSpeed(uint8_t target) {
  if (!stateMutex) return false;
  ChangeCb cb;
  bool notify = false;
  xSemaphoreTake(stateMutex, portMAX_DELAY);
  const bool accepted = scheduleSpeedLocked(target, cb, notify);
  if (accepted) markManual();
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
  if (accepted) markManual();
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
  return fanMaxSpeed.load(std::memory_order_acquire);
}
bool isEnabled() {
  return fanEnabled.load(std::memory_order_acquire);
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
  if (shouldChange && scheduleSpeedLocked(target, cb, notify)) markManual();
  xSemaphoreGive(stateMutex);
  if (notify && cb) cb(0);
}

}  // namespace Fan
