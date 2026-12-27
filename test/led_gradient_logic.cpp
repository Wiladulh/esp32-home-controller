#include "led_gradient_logic.h"

#include <cstdlib>
#include <iostream>

int main() {
  if (LedGradientLogic::cycleDurationMs(1) != 120000UL) return 1;
  if (LedGradientLogic::cycleDurationMs(10) != 12000UL) return 2;
  if (LedGradientLogic::cycleDurationMs(0) != 120000UL) return 3;
  if (LedGradientLogic::cycleDurationMs(99) != 12000UL) return 4;
  if (LedGradientLogic::hueAt(0, 5) != 0) return 5;
  if (LedGradientLogic::hueAt(60000, 1) < 32760 || LedGradientLogic::hueAt(60000, 1) > 32775) return 6;
  if (LedGradientLogic::hueAt(120000, 1) != 0) return 7;
  if (LedGradientLogic::hueAt(12000, 10) != 0) return 8;
  std::cout << "Smooth gradient timing tests passed\n";
  return 0;
}
