#pragma once

namespace Alarm {

bool begin();
void tick();
void stop();
bool active();
bool enabled();
void resetHistory();

}  // namespace Alarm
