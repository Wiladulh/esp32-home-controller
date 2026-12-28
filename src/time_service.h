#pragma once

#include "config.h"

namespace TimeService {
void begin(const RtcCfg& cfg, bool i2cBusReady);
void startNtp();
void tick();
bool rtcAvailable();
bool ntpSynced();
}  // namespace TimeService
