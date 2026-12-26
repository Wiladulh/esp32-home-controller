#include "config_validation_logic.h"

#include <iostream>
#include <limits>

int main() {
  using ConfigValidationLogic::validLandscapeMatrix;
  using ConfigValidationLogic::validNtcParameters;

  if (!validNtcParameters(100000, 100000, 3950.0f, 25.0f)) return 1;
  if (!validNtcParameters(1000, 1000000, 1000.0f, -20.0f)) return 2;
  if (!validNtcParameters(1000000, 1000, 6000.0f, 100.0f)) return 3;
  if (validNtcParameters(999, 100000, 3950.0f, 25.0f)) return 4;
  if (validNtcParameters(100000, 1000001, 3950.0f, 25.0f)) return 5;
  if (validNtcParameters(100000, 100000, 999.0f, 25.0f)) return 6;
  if (validNtcParameters(100000, 100000, 6001.0f, 25.0f)) return 7;
  if (validNtcParameters(100000, 100000, 3950.0f, -20.1f)) return 8;
  if (validNtcParameters(100000, 100000, 3950.0f, 100.1f)) return 9;
  if (validNtcParameters(100000, 100000, std::numeric_limits<float>::infinity(), 25.0f)) return 10;

  if (!ConfigValidationLogic::validAlarmPattern(0, 0)) return 11;
  if (!ConfigValidationLogic::validAlarmPattern(2, 0)) return 12;
  if (!ConfigValidationLogic::validAlarmPattern(3, 1)) return 13;
  if (ConfigValidationLogic::validAlarmPattern(3, 0)) return 14;
  if (ConfigValidationLogic::validAlarmPattern(4, 1)) return 15;

  if (!validLandscapeMatrix(8, 24)) return 16;
  if (!validLandscapeMatrix(8, 32)) return 17;
  if (validLandscapeMatrix(7, 24)) return 18;
  if (validLandscapeMatrix(8, 21)) return 19;
  if (validLandscapeMatrix(16, 16)) return 20;
  if (validLandscapeMatrix(8, 0)) return 21;

  std::cout << "Configuration validation boundary tests passed\n";
  return 0;
}
