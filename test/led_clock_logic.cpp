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

  // Landscape HH:MM (24 x 8), 5x7 glyphs: 5 + 1 + 5 + 2 + 5 + 1 + 5 = 24 columns.
  assert(MATRIX_COLUMNS == 8 && MATRIX_ROWS == 24);
  assert(LANDSCAPE_WIDTH == MATRIX_ROWS && LANDSCAPE_HEIGHT == MATRIX_COLUMNS);
  assert(BIG_GLYPH_W == 5 && BIG_GLYPH_H == 7);
  assert(BIG_X_H1 == 0 && BIG_X_H2 == 6 && BIG_COLON_X == 11 && BIG_X_M1 == 13 && BIG_X_M2 == 19);
  assert(BIG_X_H2 - (BIG_X_H1 + BIG_GLYPH_W) == 1);              // gap between H1 and H2
  assert(BIG_X_M1 - BIG_COLON_X == 2);                           // colon sits in the 2-column gap
  assert(BIG_X_M2 - (BIG_X_M1 + BIG_GLYPH_W) == 1);              // gap between M1 and M2
  assert(BIG_X_M2 + BIG_GLYPH_W == LANDSCAPE_WIDTH);             // full width, no spare column
  assert(BIG_GLYPH_H <= LANDSCAPE_HEIGHT);

  // Digit styles: every style draws inside its own cell, and the standard style is unchanged.
  assert(DIGIT_STYLE_COUNT == 6);
  for (uint8_t digit = 0; digit < 10; ++digit) {
    for (int row = 0; row < BIG_GLYPH_H; ++row) {
      for (int col = 0; col < BIG_GLYPH_W; ++col) {
        // Bold only adds pixels, and it never draws past the right edge of the cell.
        if (standardPixel(digit, row, col)) assert(digitPixel(DIGIT_BOLD, digit, row, col));
        // Rounded and dotted only remove pixels from the standard glyph.
        if (digitPixel(DIGIT_ROUNDED, digit, row, col)) assert(standardPixel(digit, row, col));
        assert(digitPixel(DIGIT_STANDARD, digit, row, col) == standardPixel(digit, row, col));
      }
      // The four corners of the top and bottom rows are never lit in the rounded style.
      assert(!digitPixel(DIGIT_ROUNDED, digit, 0, 0));
      assert(!digitPixel(DIGIT_ROUNDED, digit, 0, BIG_GLYPH_W - 1));
      assert(!digitPixel(DIGIT_ROUNDED, digit, BIG_GLYPH_H - 1, 0));
      assert(!digitPixel(DIGIT_ROUNDED, digit, BIG_GLYPH_H - 1, BIG_GLYPH_W - 1));
    }
  }
  // Seven-segment: the digit 8 lights every segment, the digit 1 only the right side.
  for (int row = 0; row < BIG_GLYPH_H; ++row) {
    for (int col = 0; col < BIG_GLYPH_W; ++col) {
      // Digit 8: top, middle and bottom bars plus both sides, so every pixel of the outline is lit.
      const bool bar = row == 0 || row == 3 || row == 6;
      const bool side = col == 0 || col == BIG_GLYPH_W - 1;
      assert(digitPixel(DIGIT_SEVEN_SEGMENT, 8, row, col) == (bar || side));
      // Digit 1: only the right side (segments b and c) is lit, plus nothing on the left.
      if (col == 0) assert(!digitPixel(DIGIT_SEVEN_SEGMENT, 1, row, col));
    }
  }
  assert(digitPixel(DIGIT_SEVEN_SEGMENT, 1, 1, BIG_GLYPH_W - 1));
  assert(digitPixel(DIGIT_SEVEN_SEGMENT, 1, 5, BIG_GLYPH_W - 1));
  // Small style: 3x5 cell, glyph 1 lights its own middle column only in the rows that use it.
  assert(SMALL_GLYPH_W == 3 && SMALL_GLYPH_H == 5 && SMALL_Y + SMALL_GLYPH_H <= LANDSCAPE_HEIGHT);
  assert(digitPixel(DIGIT_SMALL, 1, 0, 1) && !digitPixel(DIGIT_SMALL, 1, 0, 0));
  assert(!digitPixel(DIGIT_SMALL, 1, 0, 3));
  assert(SMALL_X_H2 - (SMALL_X_H1 + SMALL_GLYPH_W) == 1);
  assert(SMALL_X_M1 - SMALL_COLON_X == 3);
  assert(SMALL_X_M2 + SMALL_GLYPH_W <= LANDSCAPE_WIDTH);
  for (uint8_t digit = 0; digit < 10; ++digit) {
    for (uint8_t row = 0; row < SMALL_GLYPH_H; ++row) assert(GLYPH_3X5[digit][row] <= 0x07);
  }
  for (uint8_t value = 0; value < 10; ++value) {
    for (uint8_t style = 0; style < DIGIT_STYLE_COUNT; ++style) {
      // Each style lights at least one pixel for every digit.
      bool any = false;
      for (int row = 0; row < BIG_GLYPH_H; ++row) {
        for (int col = 0; col < BIG_GLYPH_W; ++col) any = any || digitPixel(style, value, row, col);
      }
      assert(any);
    }
  }
  for (uint8_t row : BIG_COLON_ROWS) assert(row < BIG_GLYPH_H);
  // Glyph rows use only the five columns of the glyph, and all ten digits differ.
  for (uint8_t digit = 0; digit < 10; ++digit) {
    for (uint8_t row = 0; row < BIG_GLYPH_H; ++row) assert(GLYPH_5X7[digit][row] <= 0x1F);
    for (uint8_t other = digit + 1; other < 10; ++other) {
      bool same = true;
      for (uint8_t row = 0; row < BIG_GLYPH_H; ++row) same = same && GLYPH_5X7[digit][row] == GLYPH_5X7[other][row];
      assert(!same);
    }
  }

  // 5x8 font: eight rows, five columns, every digit distinct, colon rows inside the cell.
  for (uint8_t digit = 0; digit < 10; ++digit) {
    for (uint8_t row = 0; row < FONT8_HEIGHT; ++row) assert(GLYPH_5X8[digit][row] <= 0x1F);
    for (uint8_t other = digit + 1; other < 10; ++other) {
      bool same = true;
      for (uint8_t row = 0; row < FONT8_HEIGHT; ++row) same = same && GLYPH_5X8[digit][row] == GLYPH_5X8[other][row];
      assert(!same);
    }
  }
  for (uint8_t row : FONT8_COLON_ROWS) assert(row < FONT8_HEIGHT);
  assert(font8Pixel(1, 0, 2) && !font8Pixel(1, 0, 0));   // "1" top pixel sits in the middle column
  assert(!font8Pixel(8, -1, 0) && !font8Pixel(8, 8, 0) && !font8Pixel(8, 0, 5) && !font8Pixel(10, 0, 0));
  assert(FONT_5X7 == 0 && FONT_5X8 == 1);

  // Panel mask: panel 1 = chain indexes 0..63, panel 2 = 64..127, panel 3 = 128..191.
  assert(panelEnabled(PANEL_MASK_ALL, 0) && panelEnabled(PANEL_MASK_ALL, 191));
  assert(panelEnabled(0x05, 63) && !panelEnabled(0x05, 64) && panelEnabled(0x05, 128));
  assert(!panelEnabled(0x02, 0) && panelEnabled(0x02, 64) && !panelEnabled(0x02, 191));
  assert(!panelEnabled(PANEL_MASK_ALL, 192) && !panelEnabled(PANEL_MASK_ALL, -1));
  assert(!panelEnabled(0x00, 0));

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
