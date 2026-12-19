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
  assert(brightnessPercentToRaw(0) == 8);   // clamped to the 3% minimum
  assert(brightnessPercentToRaw(3) == 8);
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

  // Fixed 8 x 24 matrix: three 5-row lines at rows 2, 9 and 16, one per 8-row panel.
  assert(MATRIX_COLUMNS == 8 && MATRIX_ROWS == 24 && PANEL_SIZE == 8);
  assert(stackedLineY(0) == 2 && stackedLineY(1) == 9 && stackedLineY(2) == 16);
  assert(stackedLineY(DATE_LINE) == 16);
  for (uint8_t line = 0; line < 3; ++line) {
    const int top = stackedLineY(line);
    assert(top >= 0 && top + LINE_HEIGHT <= MATRIX_ROWS);       // line fits on the matrix
    assert(top / PANEL_SIZE == (top + LINE_HEIGHT - 1) / PANEL_SIZE);  // and inside one panel
  }
  // Gap between lines is two rows, and the date block (panel 3) is the last 8 rows.
  assert(stackedLineY(1) - stackedLineY(0) - LINE_HEIGHT == 2);
  assert(stackedLineY(2) - stackedLineY(1) - LINE_HEIGHT == 2);
  assert(stackedLineY(DATE_LINE) + PANEL_SIZE == MATRIX_ROWS);

  // Automatic mode: the date color is never the same palette entry as the time.
  for (uint8_t index = 0; index < AUTO_PALETTE_SIZE; ++index) {
    const uint8_t dateIndex = dateColorPaletteIndex(index);
    assert(dateIndex < AUTO_PALETTE_SIZE);
    assert(dateIndex != index);
    assert(dateColorPaletteIndex(dateIndex) == index);  // symmetric pairs
  }

  // Landscape HH:MM (24 x 8), 4x7 glyphs: a one-column gap on each side of the colon.
  assert(LANDSCAPE_WIDTH == MATRIX_ROWS && LANDSCAPE_HEIGHT == MATRIX_COLUMNS);
  assert(BIG_GLYPH_W == 4 && BIG_GLYPH_H == 7);
  assert(BIG_X_H1 == 1 && BIG_X_H2 == 6 && BIG_COLON_X == 11 && BIG_X_M1 == 13 && BIG_X_M2 == 18);
  assert(BIG_X_H2 - (BIG_X_H1 + BIG_GLYPH_W) == 1);             // gap between H1 and H2
  assert(BIG_COLON_X - (BIG_X_H2 + BIG_GLYPH_W) == 1);          // clear space before the colon
  assert(BIG_X_M1 - BIG_COLON_X == 2);                          // clear space after the colon
  assert(BIG_X_M2 - (BIG_X_M1 + BIG_GLYPH_W) == 1);             // gap between M1 and M2
  assert(BIG_X_M2 + BIG_GLYPH_W <= LANDSCAPE_WIDTH);
  assert(BIG_GLYPH_H <= LANDSCAPE_HEIGHT);
  for (uint8_t row : BIG_COLON_ROWS) assert(row < BIG_GLYPH_H);
  // Glyph rows use only the four columns of the glyph, and all ten digits differ.
  for (uint8_t digit = 0; digit < 10; ++digit) {
    for (uint8_t row = 0; row < BIG_GLYPH_H; ++row) assert(GLYPH_4X7[digit][row] <= 0x0F);
    for (uint8_t other = digit + 1; other < 10; ++other) {
      bool same = true;
      for (uint8_t row = 0; row < BIG_GLYPH_H; ++row) same = same && GLYPH_4X7[digit][row] == GLYPH_4X7[other][row];
      assert(!same);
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
