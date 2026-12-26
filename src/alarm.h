#pragma once

namespace Alarm {

bool begin();
void tick();
void stop();
bool active();
bool enabled();

}  // namespace Alarm
