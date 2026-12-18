#include "led_clock_logic.h"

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

  assert(brightnessPercentToRaw(25) == 64);
  assert(brightnessPercentToRaw(50) == 128);
  assert(brightnessPercentToRaw(100) == 255);
  assert(brightnessPercentToRaw(0) == 64);
  assert(thermalCutoffReached(75.0f));
  assert(thermalCutoffReached(76.0f));
  assert(!thermalCutoffReached(74.9f));
  assert(thermalResetEligible(70.0f));
  assert(thermalResetEligible(68.0f));
  assert(!thermalResetEligible(70.1f));

  // Preserve the original top-left, row-serpentine mapping by default.
  assert(pixelIndex(8, 15, 0, 0, false) == 0);
  assert(pixelIndex(8, 15, 7, 0, false) == 7);
  assert(pixelIndex(8, 15, 0, 1, false) == 15);
  assert(pixelIndex(8, 15, 7, 1, false) == 8);
  assert(pixelIndex(8, 15, -1, 0, false) == -1);

  // Starting corner changes the physical origin without changing wiring.
  assert(pixelIndex(8, 15, 0, 0, false, 0, 0, false) == 0);
  assert(pixelIndex(8, 15, 0, 0, false, 1, 0, false) == 7);
  assert(pixelIndex(8, 15, 0, 0, false, 2, 0, false) == 112);
  assert(pixelIndex(8, 15, 0, 0, false, 3, 0, false) == 119);

  // Progressive rows do not reverse every other row.
  assert(pixelIndex(8, 15, 0, 1, false, 0, 0, false) == 15);
  assert(pixelIndex(8, 15, 0, 1, false, 0, 1, false) == 8);

  // Reverse order is a final whole-chain reversal.
  assert(pixelIndex(8, 15, 0, 0, false, 0, 0, true) == 119);
  assert(pixelIndex(8, 15, 7, 14, false, 0, 0, true) == 0);
  assert(pixelIndex(8, 15, 0, 0, false, 4, 0, false) == -1);
  assert(pixelIndex(8, 15, 0, 0, false, 0, 2, false) == -1);

  // Every supported mapping must produce a unique in-range index in both orientations.
  for (bool landscape : {false, true}) {
    const int width = landscape ? 15 : 8;
    const int height = landscape ? 8 : 15;
    for (uint8_t corner = 0; corner < 4; ++corner) {
      for (uint8_t pattern = 0; pattern < 2; ++pattern) {
        for (bool reverse : {false, true}) {
          std::set<int> indices;
          for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
              const int index = pixelIndex(8, 15, x, y, landscape, corner, pattern, reverse);
              assert(index >= 0 && index < 120);
              indices.insert(index);
            }
          }
          assert(indices.size() == 120);
          assert(*indices.begin() == 0 && *indices.rbegin() == 119);
        }
      }
    }
  }

  // Stacked numeric lines use the full height and never overlap.
  assert(stackedLineY(15, 0) == 0 && stackedLineY(15, 1) == 5 && stackedLineY(15, 2) == 10);
  assert(stackedLineY(24, 0) == 0 && stackedLineY(24, 1) == 9 && stackedLineY(24, 2) == 19);
  for (uint8_t rows = 15; rows <= 32; ++rows) {
    assert(stackedLineY(rows, 0) == 0);
    assert(stackedLineY(rows, 2) + 5 == rows);  // bottom line ends on the last row
    assert(stackedLineY(rows, 1) - stackedLineY(rows, 0) >= 5);
    assert(stackedLineY(rows, 2) - stackedLineY(rows, 1) >= 5);
  }
  // 8x24 matrix: each line sits inside one 8-row panel, so the seconds line lands on panel 3.
  for (int line = 0; line < 3; ++line) {
    const int top = stackedLineY(24, static_cast<uint8_t>(line));
    assert(top / 8 == (top + 4) / 8);
  }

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
