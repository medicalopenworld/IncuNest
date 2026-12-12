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
  if (filtered > 0.0f) {
    rpm_ = 2.0 * kFanRpmConversion / static_cast<double>(filtered);
  }
}

void FanSpeed::tick(uint32_t now_ms)
{
  if (spinning_ && now_ms - last_ms_ > kFanTimeoutMs) {
    spinning_ = false;
    rpm_      = 0.0;
  }
}
