#include "ntc_logic.h"

#include <cassert>
#include <cmath>

int main() {
  using namespace NtcLogic;

  double resistance = 0.0;
  assert(resistanceFromDivider(1650.0, 3300.0, 80500.0, resistance));
  assert(std::fabs(resistance - 80500.0) < 1.0);

  double temperature = 0.0;
  assert(temperatureC(100000.0, 100000.0, 3950.0, 25.0, temperature));
  assert(std::fabs(temperature - 25.0) < 0.01);

  assert(temperatureC(50000.0, 100000.0, 3950.0, 25.0, temperature));
  assert(temperature > 25.0);
  assert(temperatureC(200000.0, 100000.0, 3950.0, 25.0, temperature));
  assert(temperature < 25.0);

  assert(!resistanceFromDivider(0.0, 3300.0, 80500.0, resistance));
  assert(!resistanceFromDivider(3299.0, 3300.0, 80500.0, resistance));
  assert(!temperatureC(0.0, 100000.0, 3950.0, 25.0, temperature));
  assert(!temperatureC(100000.0, 100000.0, 0.0, 25.0, temperature));
  assert(!temperatureC(100000.0, 100000.0, 3950.0, 200.0, temperature));
  return 0;
}
