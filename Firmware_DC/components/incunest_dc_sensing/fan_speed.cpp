#include "fan_speed.h"

void FanSpeed::period(uint32_t period_us, uint32_t now_ms)
{
  if (period_us == 0 || period_us > kFanTimeoutMs * 1000u) {
    dropped_++;
    return;
  }
  if (!spinning_) {
    filter_.prime(static_cast<float>(period_us));
  }
  spinning_ = true;
  last_ms_  = now_ms;
  const float filtered = filter_(static_cast<float>(period_us));
  // While the fan speeds up from standstill the filter, started on a long
  // first period, rings: its output falls far below the real period and even
  // crosses zero. A period shorter than any real fan's is not a speed: the
  // period itself is used then (already cleared of glitches upstream).
  const float used = (filtered >= static_cast<float>(kFanMinPeriodUs)) ? filtered
                                                                       : static_cast<float>(period_us);
  rpm_ = 2.0 * kFanRpmConversion / static_cast<double>(used);
}

void FanSpeed::tick(uint32_t now_ms)
{
  if (spinning_ && now_ms - last_ms_ > kFanTimeoutMs) {
    spinning_ = false;
    rpm_      = 0.0;
  }
}
