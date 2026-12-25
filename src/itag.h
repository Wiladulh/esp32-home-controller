#pragma once
#include <Arduino.h>
#include <vector>
#if !defined(HC_NO_ITAG)
#include <sdkconfig.h>
#endif

// iTag single-button BLE remote, one device, drives the fan.
// Click counting: each notification counts as one press; presses closer than
// CLICK_WINDOW_MS are grouped. Learn mode exposes raw notification bytes.
// The implementation is compiled only when Bluetooth is enabled (CONFIG_BT_ENABLED)
// and HC_NO_ITAG is not defined (ESP8266 builds).

namespace ITag {

struct Found {
  String name;
  String addr;   // "AA:BB:CC:DD:EE:FF"
  int rssi;
};

struct RawEvent {
  uint32_t ms;
  String hex;    // raw notification bytes in hex
};

using ClickCb = void (*)(uint8_t clicks);

#if !defined(HC_NO_ITAG) && CONFIG_BT_ENABLED

void begin(ClickCb cb);       // initialises BLE stack (only when iTag is enabled)
void tick();                  // non-blocking: connects, reconnects, groups clicks
void startScan(uint32_t ms = 5000);   // non-blocking scan; results via scanResults()
bool scanning();
std::vector<Found> scanResults();
std::vector<RawEvent> recentRaw();
bool connected();
void stop();

#else

// Bluetooth is disabled in sdkconfig.custom or removed for this build: iTag is unavailable.
// No-op stubs keep callers unchanged.
inline void begin(ClickCb) {}
inline void tick() {}
inline void startScan(uint32_t = 5000) {}
inline bool scanning() { return false; }
inline std::vector<Found> scanResults() { return {}; }
inline std::vector<RawEvent> recentRaw() { return {}; }
inline bool connected() { return false; }
inline void stop() {}

#endif

}  // namespace ITag
