#include "led_clock_logic.h"

#include <cassert>
#include <set>

int main() {
  using namespace LedClockLogic;

  assert(validDimensions(8, 24));
  assert(landscapeHardwareSupported(8, 24));
  assert(!landscapeHardwareSupported(24, 8));
  assert(!landscapeHardwareSupported(8, 15));
  assert(static_cast<uint16_t>(8) * 24 == 192);
  assert(landscapeClockFits(24, 8));
  assert(CLOCK_DIGIT_WIDTH == 4);
  assert(CLOCK_DIGIT_X[0] == 1);
  assert(CLOCK_DIGIT_X[1] == 6);
  assert(CLOCK_COLON_X == 12);
  assert(CLOCK_DIGIT_X[2] == 14);
  assert(CLOCK_DIGIT_X[3] == 19);
  for (int i = 0; i < 4; ++i) {
    assert(CLOCK_DIGIT_X[i] >= 0);
    assert(CLOCK_DIGIT_X[i] + CLOCK_DIGIT_WIDTH <= CLOCK_LOGICAL_WIDTH);
  }
  assert(CLOCK_COLON_X - (CLOCK_DIGIT_X[1] + CLOCK_DIGIT_WIDTH) >= 2);
  assert(CLOCK_DIGIT_X[2] - (CLOCK_COLON_X + 1) >= 1);
  assert(!landscapeClockFits(23, 8));
  assert(!landscapeClockFits(24, 7));
  assert(clockDigitX(0) == 1);
  assert(clockDigitX(1) == 6);
  assert(clockDigitX(2) == 14);
  assert(clockDigitX(3) == 19);
  assert(clockDigitX(4) == -1);
  assert(clockColonVisible(0));
  assert(!clockColonVisible(1));
  assert(clockColonVisible(2));
  assert(!clockColonVisible(59));

  std::set<uint64_t> landscapeGlyphs;
  for (uint8_t digit = 0; digit < 10; ++digit) {
    uint64_t packed = 0;
    bool lit = false;
    for (int row = 0; row < CLOCK_DIGIT_HEIGHT; ++row) {
      const uint8_t bits = clockDigitGlyph(digit, row);
      assert((bits & ~0x0FU) == 0);
      packed = (packed << CLOCK_DIGIT_WIDTH) | bits;
      lit = lit || bits != 0;
    }
    assert(lit);
    landscapeGlyphs.insert(packed);
  }
  assert(landscapeGlyphs.size() == 10);
  assert(clockDigitGlyph(10, 0) == 0);
  assert(clockDigitGlyph(0, -1) == 0);
  assert(clockDigitGlyph(0, CLOCK_DIGIT_HEIGHT) == 0);

  // The 8x24 physical matrix becomes a 24x8 logical canvas in Landscape.
  assert(landscapePixelIndex(8, 24, 0, 0, false) == 0);
  assert(landscapePixelIndex(8, 24, 0, 7, false) == 7);
  assert(landscapePixelIndex(8, 24, 1, 0, false) == 15);
  assert(landscapePixelIndex(8, 24, 7, 0, false) == 63);
  assert(landscapePixelIndex(8, 24, 8, 0, false) == 64);
  assert(landscapePixelIndex(8, 24, 16, 0, false) == 128);
  assert(landscapePixelIndex(8, 24, 23, 0, false) == 191);
  assert(landscapePixelIndex(8, 24, 0, 0, true) == 191);
  assert(landscapePixelIndex(8, 24, 0, 7, true) == 184);
  assert(landscapePixelIndex(8, 24, 1, 0, true) == 176);
  assert(landscapePixelIndex(8, 24, 7, 0, true) == 128);
  assert(landscapePixelIndex(8, 24, 8, 0, true) == 127);
  assert(landscapePixelIndex(8, 24, 16, 0, true) == 63);
  assert(landscapePixelIndex(8, 24, 23, 0, true) == 0);
  assert(landscapePixelIndex(8, 24, -1, 0, false) == -1);
  assert(landscapePixelIndex(8, 24, 24, 0, false) == -1);
  assert(landscapePixelIndex(8, 24, 0, 8, false) == -1);
  for (bool startAtBlock3 : {false, true}) {
    std::set<int> indices;
    for (int y = 0; y < 8; ++y) {
      for (int x = 0; x < 24; ++x) {
        const int index = landscapePixelIndex(8, 24, x, y, startAtBlock3);
        assert(index >= 0 && index < 192);
        indices.insert(index);
      }
    }
    assert(indices.size() == 192);
    assert(*indices.begin() == 0 && *indices.rbegin() == 191);
  }
  assert(pixelIndex(8, 24, 23, 0, true) == 0);
  assert(pixelIndex(8, 24, 22, 0, true) == 15);
  assert(pixelIndex(8, 24, 23, 7, true) == 7);
  assert(pixelIndex(8, 24, 0, 0, true) == 191);
  {
    std::set<int> indices;
    for (int y = 0; y < CLOCK_LOGICAL_HEIGHT; ++y) {
      for (int x = 0; x < CLOCK_LOGICAL_WIDTH; ++x) {
        const int index = pixelIndex(8, 24, x, y, true);
        assert(index >= 0 && index < 192);
        indices.insert(index);
      }
    }
    assert(indices.size() == 192);
    assert(*indices.begin() == 0 && *indices.rbegin() == 191);
  }

  assert(validDimensions(8, 15));
  assert(validDimensions(32, 8));
  assert(validDimensions(3, 5));
  assert(validDimensions(5, 3));
  assert(!validDimensions(32, 9));
  assert(!validDimensions(0, 15));
  assert(!validDimensions(3, 3));
  assert(!validDimensions(2, 15));

  assert(brightnessPercentToRaw(2) == 8);
  assert(brightnessPercentToRaw(3) == 8);
  assert(brightnessPercentToRaw(25) == 64);
  assert(brightnessPercentToRaw(50) == 128);
  assert(brightnessPercentToRaw(100) == 255);

  // The compact font must contain ten distinct, non-empty 3x5 glyphs.
  std::set<uint32_t> glyphs;
  for (uint8_t digit = 0; digit < 10; ++digit) {
    uint32_t packed = 0;
    bool lit = false;
    for (int row = 0; row < DIGIT_HEIGHT; ++row) {
      const uint8_t bits = digitGlyph(digit, row);
      assert((bits & ~0x07U) == 0);
      packed = (packed << DIGIT_WIDTH) | bits;
      lit = lit || bits != 0;
    }
    assert(lit);
    glyphs.insert(packed);
  }
  assert(glyphs.size() == 10);
  assert(digitGlyph(10, 0) == 0);
  assert(digitGlyph(0, -1) == 0);
  assert(digitGlyph(0, DIGIT_HEIGHT) == 0);
  assert(centeredPairX(7) == 0);
  assert(centeredPairX(8) == 0);
  assert(centeredPairX(9) == 1);
  assert(centeredPairX(15) == 4);
  assert(centeredPairX(6) == -1);
  assert(brightnessPercentToRaw(0) == 8);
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
  return 0;
}
