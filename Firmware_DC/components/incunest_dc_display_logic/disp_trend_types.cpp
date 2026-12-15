#include "disp_trend_types.h"

#include <cmath>

TrendSample trend_empty_sample(void) {
  TrendSample s;
  for (int i = 0; i < TREND_SERIES; i++) s.v[i] = TREND_NO_DATA;
  return s;
}

int16_t trend_tenths(float value, bool ok) {
  if (!ok || !std::isfinite(value)) return TREND_NO_DATA;
  const float t = value * 10.0f;
  // Saturate before converting: lroundf of a huge float is undefined, and
  // -32768 is TREND_NO_DATA, so the readable floor is -32767.
  if (t >= 32767.0f) return 32767;
  if (t <= -32767.0f) return -32767;
  return (int16_t)lroundf(t);
}
