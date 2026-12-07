#include "led_clock_logic.h"

#include <array>
#include <cassert>
#include <set>

int main() {
  using namespace LedClockLogic;

  assert(validDimensions(8, 15));
  assert(validDimensions(32, 8));
  assert(validDimensions(3, 5));
  assert(validDimensions(5, 3));
  assert(!validDimensions(32, 9));
  assert(!validDimensions(0, 15));
  assert(!validDimensions(3, 3));
  assert(!validDimensions(2, 15));

  assert(pixelIndex(8, 15, 0, 0, false) == 0);
  assert(pixelIndex(8, 15, 7, 0, false) == 7);
  assert(pixelIndex(8, 15, 0, 1, false) == 15);
  assert(pixelIndex(8, 15, 7, 1, false) == 8);
  assert(pixelIndex(8, 15, -1, 0, false) == -1);

  std::set<int> portrait;
  std::set<int> landscape;
  for (int y = 0; y < 15; ++y) {
    for (int x = 0; x < 8; ++x) {
      portrait.insert(pixelIndex(8, 15, x, y, false));
      landscape.insert(pixelIndex(8, 15, y, 7 - x, true));
    }
  }
  assert(portrait.size() == 120);
  assert(landscape.size() == 120);
  assert(*portrait.begin() == 0 && *portrait.rbegin() == 119);
  assert(*landscape.begin() == 0 && *landscape.rbegin() == 119);

  assert(!scheduleAllows(1079, 1080, 360));
  assert(scheduleAllows(1080, 1080, 360));
  assert(scheduleAllows(1439, 1080, 360));
  assert(scheduleAllows(0, 1080, 360));
  assert(scheduleAllows(359, 1080, 360));
  assert(!scheduleAllows(360, 1080, 360));

  assert(!scheduleAllows(479, 480, 1020));
  assert(scheduleAllows(480, 480, 1020));
  assert(scheduleAllows(1019, 480, 1020));
  assert(!scheduleAllows(1020, 480, 1020));
  assert(!scheduleAllows(100, 100, 100));
  return 0;
}
