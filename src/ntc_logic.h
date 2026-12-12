#pragma once
#include <math.h>

namespace NtcLogic {

inline bool temperatureC(double resistanceOhms, double nominalOhms, double beta,
                         double referenceC, double& temperatureOut) {
  if (!isfinite(resistanceOhms) || !isfinite(nominalOhms) || !isfinite(beta) ||
      !isfinite(referenceC) || resistanceOhms <= 0.0 || nominalOhms <= 0.0 ||
      beta < 1000.0 || beta > 6000.0 || referenceC < -20.0 || referenceC > 100.0) {
    return false;
  }
  const double t0 = referenceC + 273.15;
  const double inverseT = (1.0 / t0) + (log(resistanceOhms / nominalOhms) / beta);
  if (!isfinite(inverseT) || inverseT <= 0.0) return false;
  const double result = (1.0 / inverseT) - 273.15;
  if (!isfinite(result) || result < -40.0 || result > 150.0) return false;
  temperatureOut = result;
  return true;
}

inline bool resistanceFromDivider(double measuredMv, double supplyMv,
                                  double seriesOhms, double& resistanceOut) {
  if (!isfinite(measuredMv) || !isfinite(supplyMv) || !isfinite(seriesOhms) ||
      measuredMv <= 5.0 || supplyMv <= measuredMv + 5.0 ||
      seriesOhms < 1000.0 || seriesOhms > 1000000.0) return false;
  const double result = seriesOhms * measuredMv / (supplyMv - measuredMv);
  if (!isfinite(result) || result < 100.0 || result > 2000000.0) return false;
  resistanceOut = result;
  return true;
}

}  // namespace NtcLogic
