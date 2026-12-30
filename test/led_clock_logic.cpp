#include "led_clock_logic.h"

#include <cassert>
#include <set>

int main() {
  using namespace LedClockLogic;

  assert(validDimensions(8, 24));
  assert(validDimensions(8, 32));
  assert(!validDimensions(32, 8));
  assert(!validDimensions(3, 5));
  assert(!validDimensions(5, 3));
  assert(!validDimensions(32, 9));
  assert(!validDimensions(0, 15));
  assert(!validDimensions(3, 3));
  assert(!validDimensions(2, 15));

  assert(brightnessPercentToRaw(5) == 13);
  assert(brightnessPercentToRaw(25) == 64);
  assert(brightnessPercentToRaw(50) == 128);
  assert(brightnessPercentToRaw(100) == 255);
  assert(brightnessPercentToRaw(0) == 13);
  assert(thermalCutoffReached(75.0f));
  assert(thermalCutoffReached(76.0f));
  assert(!thermalCutoffReached(74.9f));
  assert(thermalResetEligible(70.0f));
  assert(thermalResetEligible(68.0f));
  assert(!thermalResetEligible(70.1f));

  // The physically verified matrix uses progressive rows, never serpentine.
  assert(pixelIndex(8, 24, 0, 0, false) == 0);
  assert(pixelIndex(8, 24, 7, 0, false) == 7);
  assert(pixelIndex(8, 24, 0, 1, false) == 8);
  assert(pixelIndex(8, 24, 7, 1, false) == 15);
  assert(pixelIndex(8, 24, -1, 0, false) == -1);

  // Landscape transform matches the supplied sketch: physical (7 - y, x).
  assert(pixelIndex(8, 24, 0, 0, true) == 7);
  assert(pixelIndex(8, 24, 0, 7, true) == 0);
  assert(pixelIndex(8, 24, 1, 0, true) == 15);
  assert(pixelIndex(8, 24, 23, 0, true) == 191);
  assert(pixelIndex(8, 24, 23, 7, true) == 184);
  // Panel origin is fixed to the verified first-panel progressive mapping.
  assert(pixelIndex(8, 24, 0, 0, true) == 7);
  assert(pixelIndex(8, 24, 23, 0, true) == 191);

  // Portrait and landscape mappings each cover every physical LED exactly once.
  for (bool landscape : {false, true}) {
    const int width = landscape ? 24 : 8;
    const int height = landscape ? 8 : 24;
    std::set<int> indices;
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const int index = pixelIndex(8, 24, x, y, landscape);
        assert(index >= 0 && index < 192);
        indices.insert(index);
      }
    }
    assert(indices.size() == 192);
    assert(*indices.begin() == 0 && *indices.rbegin() == 191);
  }
  assert(pixelIndex(8, 24, 0, 0, false, 4, false) == -1);

  const PortraitLayout portrait24 = portraitLayout(24);
  assert(portrait24.hourTensY == 0);
  assert(portrait24.hourOnesY == 6);
  assert(portrait24.colonY == 11);
  assert(portrait24.minuteTensY == 13);
  assert(portrait24.minuteOnesY == 19);
  assert(portrait24.minuteOnesY + 5 == 24);

  const PortraitLayout portrait22 = portraitLayout(22);
  assert(portrait22.hourTensY == 0);
  assert(portrait22.hourOnesY == 5);
  assert(portrait22.colonY == 10);
  assert(portrait22.minuteTensY == 12);
  assert(portrait22.minuteOnesY == 17);
  assert(portrait22.minuteOnesY + 5 == 22);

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
