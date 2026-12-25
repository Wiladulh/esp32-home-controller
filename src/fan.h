#pragma once
#include <Arduino.h>
#include <functional>

namespace Fan {

using ChangeCb = std::function<void(uint8_t speed)>;

#if !defined(HC_NO_FAN)

void begin();                       // configure relay outputs from config, all OFF
void tick();                        // completes pending speed transitions (non-blocking)
bool setSpeed(uint8_t speed);       // 0 = OFF, 1..maxSpeed
bool setSpeedIfCurrent(uint8_t expectedSpeed, uint8_t targetSpeed);
bool setAutoSpeedStep(uint8_t targetSpeed);
uint8_t getSpeed();
uint8_t getCommandedSpeed();
bool isTransitioning();
bool manualOverride();
bool resumeAuto();
uint8_t maxSpeed();
bool isEnabled();
void onChange(ChangeCb cb);

// iTag click handling: 1x = on/off, 2x = next speed (wraps to 1), 3x+ = ignored
void handleClicks(uint8_t clicks);

#else

// Fan removed for this build (HC_NO_FAN, e.g. ESP8266). The fan is never enabled; callers compile unchanged.
inline void begin() {}
inline void tick() {}
inline bool setSpeed(uint8_t) { return false; }
inline bool setSpeedIfCurrent(uint8_t, uint8_t) { return false; }
inline bool setAutoSpeedStep(uint8_t) { return false; }
inline uint8_t getSpeed() { return 0; }
inline uint8_t getCommandedSpeed() { return 0; }
inline bool isTransitioning() { return false; }
inline bool manualOverride() { return false; }
inline bool resumeAuto() { return false; }
inline uint8_t maxSpeed() { return 0; }
inline bool isEnabled() { return false; }
inline void onChange(ChangeCb) {}
inline void handleClicks(uint8_t) {}

#endif

}  // namespace Fan
