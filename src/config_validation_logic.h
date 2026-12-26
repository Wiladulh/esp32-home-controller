#pragma once

#include <math.h>
#include <stdint.h>

namespace ConfigValidationLogic {

inline bool validNtcParameters(uint32_t nominalOhms, uint32_t seriesOhms,
                               float beta, float referenceC) {
  return nominalOhms >= 1000U && nominalOhms <= 1000000U &&
         seriesOhms >= 1000U && seriesOhms <= 1000000U &&
         isfinite(beta) && beta >= 1000.0f && beta <= 6000.0f &&
         isfinite(referenceC) && referenceC >= -20.0f && referenceC <= 100.0f;
}

inline bool validAlarmPattern(uint8_t pattern, uint8_t buzzerType) {
  return pattern <= 3U && buzzerType <= 1U && (pattern != 3U || buzzerType == 1U);
}

inline bool validLandscapeMatrix(uint8_t columns, uint8_t rows) {
  return columns >= 8 && columns <= 32 && rows >= 22 && rows <= 32 &&
         static_cast<uint16_t>(columns) * rows <= 256U;
}

}  // namespace ConfigValidationLogic
