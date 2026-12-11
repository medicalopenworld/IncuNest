#include "system/system_clock.h"

#include <ctime>
#include <sys/time.h>

#include "freertos/FreeRTOS.h"

namespace {

portMUX_TYPE s_mux        = portMUX_INITIALIZER_UNLOCKED;
Proto_TimeSource s_source = PROTO_TIME_SOURCE_NONE;
int s_tz_quarters         = 0;
TzSource s_tz_origin      = TZ_SOURCE_NONE;

} // namespace

bool systemClockSet(uint32_t epoch_utc, Proto_TimeSource source)
{
  if (source == PROTO_TIME_SOURCE_NONE || epoch_utc < PROTO_EPOCH_MIN ||
      epoch_utc >= PROTO_EPOCH_MAX) {
    return false;
  }
  portENTER_CRITICAL(&s_mux);
  const bool accepted = source >= s_source;
  if (accepted) {
    s_source = source;
  }
  portEXIT_CRITICAL(&s_mux);
  if (!accepted) {
    return false;
  }
  const struct timeval now = {static_cast<time_t>(epoch_utc), 0};
  settimeofday(&now, nullptr);
  return true;
}

Proto_TimeSource systemClockSource(void)
{
  portENTER_CRITICAL(&s_mux);
  const Proto_TimeSource source = s_source;
  portEXIT_CRITICAL(&s_mux);
  return source;
}

uint32_t systemClockNowEpoch(void)
{
  if (systemClockSource() == PROTO_TIME_SOURCE_NONE) {
    return 0;
  }
  return static_cast<uint32_t>(time(nullptr));
}

void tz_source_set(int quarters, TzSource origin)
{
  if (quarters < PROTO_TZ_QUARTERS_MIN || quarters > PROTO_TZ_QUARTERS_MAX) {
    return;
  }
  portENTER_CRITICAL(&s_mux);
  s_tz_quarters = quarters;
  s_tz_origin   = origin;
  portEXIT_CRITICAL(&s_mux);
}

int tz_source_quarters(void)
{
  portENTER_CRITICAL(&s_mux);
  const int quarters = s_tz_quarters;
  portEXIT_CRITICAL(&s_mux);
  return quarters;
}

TzSource tz_source_origin(void)
{
  portENTER_CRITICAL(&s_mux);
  const TzSource origin = s_tz_origin;
  portEXIT_CRITICAL(&s_mux);
  return origin;
}
