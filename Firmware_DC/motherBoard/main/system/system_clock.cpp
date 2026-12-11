#include "system/system_clock.h"

#include <ctime>
#include <sys/time.h>

#include "modules/util/time_source.h"

bool systemClockSet(uint32_t epoch_utc, Proto_TimeSource source)
{
  // time_source checks the window and ranks the source; if it says no, the
  // clock is not touched.
  if (!time_source_set(epoch_utc, source)) {
    return false;
  }
  const struct timeval now = {static_cast<time_t>(epoch_utc), 0};
  if (settimeofday(&now, nullptr) != 0) {
    return false;
  }
  if (time_source_is_network(source)) {
    tz_source_drop_manual();
  }
  return true;
}

bool systemClockSetManual(uint32_t epoch_local)
{
  if (!systemClockSet(epoch_local, PROTO_TIME_SOURCE_MANUAL)) {
    return false;
  }
  // No SNTP yet to stop (the current firmware stops it here).
  tz_source_set(0, TZ_SOURCE_MANUAL);
  return true;
}

Proto_TimeSource systemClockSource(void)
{
  return time_source_origin();
}

uint32_t systemClockNowEpoch(void)
{
  if (!time_source_known()) {
    return 0;
  }
  return static_cast<uint32_t>(time(nullptr));
}
