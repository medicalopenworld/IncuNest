#include "fan_speed.h"

#include <cmath>

void FanSpeed::period(uint32_t period_us, uint32_t now_ms)
{
  if (period_us == 0 || period_us > kFanTimeoutMs * 1000u) {
    dropped_++;
    return;
  }
  if (!spinning_) {
    filter_.prime(static_cast<float>(period_us));
    off_ = 0;
  }
  spinning_ = true;
  last_ms_  = now_ms;
  const float p        = static_cast<float>(period_us);
  const float filtered = filter_(p);
  // While the fan speeds up from standstill the filter, started on a long
  // first period, rings far from the real period (fan_speed.h). Several
  // periods in a row far from its output start it again on the period.
  off_ = (std::fabs(filtered - p) > kFanReprimeDeviation * p) ? static_cast<uint8_t>(off_ + 1) : 0;
  float used = filtered;
  if (off_ >= kFanReprimeSamples) {
    filter_.prime(p);
    off_ = 0;
    used = p;
  } else if (filtered < static_cast<float>(kFanMinPeriodUs)) {
    used = p; // never a speed no real fan has (already cleared of glitches upstream)
  }
  rpm_ = 2.0 * kFanRpmConversion / static_cast<double>(used);
}

void FanSpeed::tick(uint32_t now_ms)
{
  if (spinning_ && now_ms - last_ms_ > kFanTimeoutMs) {
    spinning_ = false;
    rpm_      = 0.0;
  }
}
