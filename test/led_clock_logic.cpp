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

  // Horizontal HH:MM clock: landscape 8x24 with Progressive wiring and start corner 3 must
  // give index = x*8 + (7-y), the mapping of the verified standalone sketch.
  for (int y = 0; y < 8; ++y) {
    for (int x = 0; x < 24; ++x) {
      assert(pixelIndex(8, 24, x, y, true, 3, 1, false) == x * 8 + (7 - y));
    }
  }
  assert(horizontalClockFits(8, 24, true));
  assert(!horizontalClockFits(8, 24, false));
  assert(!horizontalClockFits(8, 15, true));

  // Glyph bitmaps: spot checks against the sketch, and nothing outside the 4x7 box.
  assert(clockGlyphPixel(8, 0, 0) && clockGlyphPixel(8, 0, 3));
  assert(clockGlyphPixel(1, 0, 0) && clockGlyphPixel(1, 0, 1) && !clockGlyphPixel(1, 0, 2));
  assert(clockGlyphPixel(7, 1, 3) && !clockGlyphPixel(7, 1, 0));
  assert(!clockGlyphPixel(8, 0, 4) && !clockGlyphPixel(10, 0, 0) && !clockGlyphPixel(8, 7, 0));

  // Clock columns must fit in 24 and must not overlap: digits at 0,5,13,18 (4 wide), colon at 10-11.
  assert(CLOCK_X_HOUR_ONES >= CLOCK_X_HOUR_TENS + CLOCK_GLYPH_W);
  assert(CLOCK_X_COLON >= CLOCK_X_HOUR_ONES + CLOCK_GLYPH_W);
  assert(CLOCK_X_MIN_TENS >= CLOCK_X_COLON + 2);
  assert(CLOCK_X_MIN_ONES >= CLOCK_X_MIN_TENS + CLOCK_GLYPH_W);
  assert(CLOCK_X_MIN_ONES + CLOCK_GLYPH_W <= 24);
  return 0;
}
