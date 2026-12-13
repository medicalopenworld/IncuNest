#include "clock_keep.h"

#include <cstddef>
#include <cstring>

#include "modules/util/time_source.h" // TIME_SOURCE_MIN_EPOCH, TIME_SOURCE_MAX_EPOCH

namespace {

constexpr uint32_t kMagic   = 0x434B4550u; // "CKEP"
constexpr uint16_t kVersion = 1;

uint32_t crc32(const uint8_t *data, size_t len)
{
  uint32_t crc = 0xFFFFFFFFu;
  for (size_t i = 0; i < len; ++i) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; ++bit) {
      crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
  }
  return ~crc;
}

uint32_t checkOf(const ClockKeepRecord &record)
{
  return crc32(reinterpret_cast<const uint8_t *>(&record), offsetof(ClockKeepRecord, check));
}

} // namespace

ClockKeepRecord clockKeepMake(int64_t wall_us, uint64_t rtc_us, Proto_TimeSource source,
                              int tz_quarters, TzSource tz_source)
{
  ClockKeepRecord record;
  std::memset(&record, 0, sizeof(record));
  record.magic       = kMagic;
  record.version     = kVersion;
  record.source      = static_cast<uint8_t>(source);
  record.tz_quarters = static_cast<int8_t>(tz_quarters);
  record.tz_source   = static_cast<uint8_t>(tz_source);
  record.wall_us     = wall_us;
  record.rtc_us      = rtc_us;
  record.check       = checkOf(record);
  return record;
}

bool clockKeepValid(const ClockKeepRecord &record)
{
  return record.magic == kMagic && record.version == kVersion && record.check == checkOf(record);
}

ClockKeepRestore clockKeepRestore(const ClockKeepRecord &record, uint64_t rtc_now_us,
                                  bool rtc_kept)
{
  ClockKeepRestore out = {};
  out.source           = PROTO_TIME_SOURCE_NONE;
  out.tz_source        = TZ_SOURCE_NONE;
  if (!rtc_kept) {
    out.result = ClockKeepResult::PowerLost;
    return out;
  }
  if (!clockKeepValid(record)) {
    out.result = ClockKeepResult::NoRecord;
    return out;
  }
  const auto source = static_cast<Proto_TimeSource>(record.source);
  if (source == PROTO_TIME_SOURCE_NONE || source > PROTO_TIME_SOURCE_MANUAL) {
    out.result = ClockKeepResult::NoTime;
    return out;
  }
  if (rtc_now_us < record.rtc_us) {
    out.result = ClockKeepResult::CounterBack;
    return out;
  }
  out.age_us = rtc_now_us - record.rtc_us;
  if (out.age_us > kClockKeepMaxAgeUs) {
    out.result = ClockKeepResult::TooOld;
    return out;
  }
  const int64_t wall_us = record.wall_us + static_cast<int64_t>(out.age_us);
  const int64_t seconds = wall_us / 1000000;
  if (wall_us < 0 || seconds < static_cast<int64_t>(TIME_SOURCE_MIN_EPOCH) ||
      seconds >= static_cast<int64_t>(TIME_SOURCE_MAX_EPOCH)) {
    out.result = ClockKeepResult::OutOfWindow;
    return out;
  }
  out.result      = ClockKeepResult::Restored;
  out.wall_us     = wall_us;
  out.source      = (source == PROTO_TIME_SOURCE_MANUAL) ? PROTO_TIME_SOURCE_RTC : source;
  out.tz_quarters = record.tz_quarters;
  out.tz_source   = static_cast<TzSource>(record.tz_source);
  return out;
}

const char *clockKeepResultName(ClockKeepResult result)
{
  switch (result) {
    case ClockKeepResult::Restored:    return "restored";
    case ClockKeepResult::PowerLost:   return "power_lost";
    case ClockKeepResult::NoRecord:    return "no_record";
    case ClockKeepResult::NoTime:      return "no_time";
    case ClockKeepResult::CounterBack: return "counter_back";
    case ClockKeepResult::TooOld:      return "too_old";
    case ClockKeepResult::OutOfWindow: return "out_of_window";
  }
  return "?";
}
