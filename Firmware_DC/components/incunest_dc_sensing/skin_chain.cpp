#include "skin_chain.h"

#include <cmath>

#include "skin_probe.h"

namespace {

// ~50.6 degC and ~4.5 degC on the YSI 400: outside, a fault, not a reading.
// The table of skin_probe.cpp covers the whole range between them.
constexpr float kShortOhms = 800.0f;
constexpr float kOpenOhms  = 6000.0f;

} // namespace

SkinProbeReading skinProbeFault(float millivolts)
{
  const float rntc = adcToResistance(millivolts);
  if (std::isnan(rntc)) {
    return (millivolts <= 0.0f) ? SkinProbeReading::Short : SkinProbeReading::Open;
  }
  if (rntc < kShortOhms) {
    return SkinProbeReading::Short;
  }
  if (rntc > kOpenOhms) {
    return SkinProbeReading::Open;
  }
  return SkinProbeReading::Ok;
}

SkinResult SkinChain::update(float millivolts, bool saturated, const SkinCalibration &cal)
{
  SkinResult r = {false, SkinProbeReading::Open, 0.0f, 0.0f};
  if (saturated) {
    return r;
  }
  r.reading = skinProbeFault(millivolts);
  if (r.reading != SkinProbeReading::Ok) {
    return r;
  }
  const float raw = adcToCelsius(millivolts);
  if (std::isnan(raw)) {
    return r; // not reached: the table spans 792 ohm to 6137 ohm
  }
  // Only the first valid reading since start-up primes the filter, as in the
  // current firmware (a probe plugged back in later goes through the filter
  // from where it was).
  if (!primed_) {
    filter_.prime(raw);
    primed_ = true;
  }
  float t    = filter_(raw);
  r.filtered = t;
  if (cal.rawRange != 0.0f) {
    t = ((t - cal.rawLow) * cal.referenceRange) / cal.rawRange + cal.referenceLow;
  }
  t += cal.fineTune;
  if (!std::isfinite(t)) {
    return r; // a calibration that is not a number: no reading, never a valid NaN
  }
  if (t < 0.0f) {
    t = 0.0f;
  }
  r.valid   = true;
  r.celsius = t;
  return r;
}
