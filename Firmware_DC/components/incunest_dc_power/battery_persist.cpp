#include "battery_persist.h"

bool batteryPersistDue(int saved_pct, const BatteryGauge &gauge)
{
  if (!gauge.known || gauge.state == BATT_GAUGE_UNKNOWN) {
    return false;
  }
  const int pct = gauge.percent;
  if (saved_pct < 0) {
    return true;
  }
  const int diff      = pct - saved_pct;
  const bool full_now = (pct == 100 && saved_pct != 100);
  return diff >= kBatteryPersistStepPct || diff <= -kBatteryPersistStepPct || full_now;
}
