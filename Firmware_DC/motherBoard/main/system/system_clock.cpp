#include "system/system_clock.h"

#include <ctime>
#include <sys/time.h>

#include "clock_keep.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_rtc_time.h"
#include "esp_system.h"
#include "modules/util/time_source.h"

namespace {

const char *const TAG = "clock";

// RTC memory that start-up does not clear: it survives every restart but a
// loss of power, after which it holds noise that clockKeepValid() rejects.
RTC_NOINIT_ATTR ClockKeepRecord s_keep;

ClockKeepResult s_keep_result = ClockKeepResult::NoRecord;
uint64_t        s_keep_age_us = 0;

// Reset reasons that keep the RTC counter running. Left out on purpose: the
// power-on reset, the reset pin (CHIP_PU, which is a power-on of the chip)
// and the brown-out, after which neither the counter nor the memory is
// trusted.
bool rtcKeptBy(esp_reset_reason_t reason)
{
  switch (reason) {
    case ESP_RST_SW:
    case ESP_RST_PANIC:
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT:
    case ESP_RST_DEEPSLEEP:
    case ESP_RST_USB:
      return true;
    default:
      return false;
  }
}

} // namespace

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
  // A manual zone of zero may be the manual time of before finding PRB-93, or
  // of the current firmware (the RTC of the display keeps it across an
  // update): local time kept as if it were UTC. Once the network gives the
  // real UTC that zero is not true any more, and it is dropped. A zone the
  // operator picked, which is not zero, stays. (One picked as UTC+00:00 is
  // dropped too: the time shown is the same, marked UTC.)
  if (time_source_is_network(source) && tz_source_quarters() == 0) {
    tz_source_drop_manual();
  }
  systemClockKeepSave();
  return true;
}

bool systemClockSetManual(uint32_t epoch_utc, int tz_quarters)
{
  if (tz_quarters < TZ_QUARTER_MIN || tz_quarters > TZ_QUARTER_MAX ||
      !systemClockSet(epoch_utc, PROTO_TIME_SOURCE_MANUAL)) {
    return false;
  }
  // No SNTP yet to stop (the current firmware stops it here).
  tz_source_set(tz_quarters, TZ_SOURCE_MANUAL);
  systemClockKeepSave(); // again, now with the time zone of a manual time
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

void systemClockKeepSave(void)
{
  struct timeval now = {};
  gettimeofday(&now, nullptr);
  const int64_t wall_us = static_cast<int64_t>(now.tv_sec) * 1000000LL + now.tv_usec;
  // Written whole, then checked whole after a restart: a restart in the middle
  // of this copy leaves a record whose check fails, and nothing comes back.
  s_keep = clockKeepMake(wall_us, esp_rtc_get_time_us(), time_source_origin(),
                         tz_source_quarters(), tz_source_origin());
}

bool systemClockKeepRestore(void)
{
  const esp_reset_reason_t reason = esp_reset_reason();
  const ClockKeepRestore   r      = clockKeepRestore(s_keep, esp_rtc_get_time_us(), rtcKeptBy(reason));
  s_keep_result                   = r.result;
  s_keep_age_us                   = r.age_us;
  if (r.result != ClockKeepResult::Restored) {
    ESP_LOGI(TAG, "kept time not restored: %s (reset reason %d)", clockKeepResultName(r.result),
             static_cast<int>(reason));
    return false;
  }
  const uint32_t epoch = static_cast<uint32_t>(r.wall_us / 1000000);
  if (!time_source_set(epoch, r.source)) {
    s_keep_result = ClockKeepResult::OutOfWindow;
    return false;
  }
  const struct timeval now = {static_cast<time_t>(epoch),
                              static_cast<suseconds_t>(r.wall_us % 1000000)};
  settimeofday(&now, nullptr);
  if (r.tz_source != TZ_SOURCE_NONE) {
    tz_source_set(r.tz_quarters, r.tz_source);
  }
  ESP_LOGI(TAG, "kept time restored: epoch %lu, src %d, tzq %d, tzsrc %d, record %lu ms old",
           static_cast<unsigned long>(epoch), static_cast<int>(r.source), r.tz_quarters,
           static_cast<int>(r.tz_source), static_cast<unsigned long>(r.age_us / 1000));
  systemClockKeepSave();
  return true;
}

const char *systemClockKeepResult(void)
{
  return clockKeepResultName(s_keep_result);
}

uint32_t systemClockKeepAgeMs(void)
{
  return static_cast<uint32_t>(s_keep_age_us / 1000);
}
