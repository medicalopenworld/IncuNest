/*
 * The wall clock kept across a restart of the motherBoard (finding PRB-80).
 *
 * The motherBoard is the only authority on the time of the device, and with
 * no network its only source after a restart is the RTC of the display, which
 * the current display offers once per start of its own. A restart of the
 * motherBoard alone (a fault, a watchdog, an update) left it with no time.
 *
 * What survives a restart that is not a loss of power: the RTC counter of the
 * chip, which keeps counting, and the RTC memory that is not initialised at
 * start-up (RTC_NOINIT). So every few seconds the motherBoard writes there the
 * time, its source and time zone, and the RTC counter at that moment; after a
 * restart it takes the written time plus what the counter counted since. The
 * error is that of the RTC clock over those few seconds, not over the whole
 * time since the clock was set.
 *
 * After a loss of power nothing comes back: the RTC counter starts again from
 * zero and the memory holds noise, which the checks below reject.
 *
 * Pure logic: no ESP-IDF, so it is tested on a PC.
 */
#pragma once

#include <cstdint>

#include "protocol.h" // Proto_TimeSource, TzSource

// Written as it is to RTC memory: plain data, fixed size.
struct ClockKeepRecord {
  uint32_t magic;
  uint16_t version;
  uint8_t  source;   // Proto_TimeSource of the time
  int8_t   tz_quarters;
  uint8_t  tz_source; // TzSource
  uint8_t  reserved[3];
  int64_t  wall_us;  // Unix time, UTC, in microseconds
  uint64_t rtc_us;   // RTC counter of the chip at the same moment
  uint32_t check;    // CRC-32 of everything above
};

// A record more than this old when the motherBoard starts again is not used:
// it is written every 10 s, so an older one means it stopped being written,
// and the RTC clock (an RC oscillator) is only trusted over a short span.
constexpr uint64_t kClockKeepMaxAgeUs = 10ull * 60ull * 1000000ull;

ClockKeepRecord clockKeepMake(int64_t wall_us, uint64_t rtc_us, Proto_TimeSource source,
                              int tz_quarters, TzSource tz_source);

// Magic, version and check right.
bool clockKeepValid(const ClockKeepRecord &record);

enum class ClockKeepResult : uint8_t {
  Restored,
  PowerLost,    // the restart cleared the RTC: nothing to give back
  NoRecord,     // magic, version or check wrong (noise after power-on)
  NoTime,       // the record says the clock had no time
  CounterBack,  // the RTC counter is behind the record: it was cleared
  TooOld,       // see kClockKeepMaxAgeUs
  OutOfWindow,  // the result is not a plausible date
};

struct ClockKeepRestore {
  ClockKeepResult  result;
  int64_t          wall_us;  // the time now, when Restored
  Proto_TimeSource source;   // the rank it comes back with
  int              tz_quarters;
  TzSource         tz_source;
  uint64_t         age_us;   // time since the record was written
};

// rtc_kept: the reset reason keeps the RTC counter (software restart, panic,
// watchdog of the tasks or of the interrupts), as the motherBoard reads it.
//
// The time comes back with the rank it had: it is the same clock, still
// counting. The one exception is a time set by hand, which comes back with
// the rank of the RTC of the display: by the protocol a manual time rules only
// until the next restart (PROTOCOL.md, HMI,SET_TIME), and the time zone stays
// as it was, MANUAL: the one the operator picked with that time (finding
// PRB-93; before it, 0, with the local time typed kept as the epoch).
ClockKeepRestore clockKeepRestore(const ClockKeepRecord &record, uint64_t rtc_now_us,
                                  bool rtc_kept);

const char *clockKeepResultName(ClockKeepResult result);
