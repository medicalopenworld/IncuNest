/*
 * Wall clock of the motherBoard. The motherBoard is the only authority on the
 * time of the device: the display only offers what its RTC kept and shows
 * what is broadcast to it (PROTOCOL.md, CTRL,TIME).
 *
 * The ranking of sources and the time-zone policy are those of the current
 * firmware, from incunest_dc_logic (time_source, tz_source). Sources so far:
 * the RTC of the display and the manual setting from the display. NTP and the
 * mobile network arrive with their stages.
 *
 * Writers run in the communication task only; readers anywhere.
 */
#pragma once

#include <cstdint>

#include "modules/util/tz_source.h" // tz_source_set(), tz_source_quarters(), tz_source_origin()
#include "protocol.h"

// Sets the clock if `source` ranks at least as high as the one that set it
// before and the epoch is a plausible date. true if the clock was set.
bool systemClockSet(uint32_t epoch_utc, Proto_TimeSource source);

// The time typed by the operator, with the time zone picked with it (finding
// PRB-93): the epoch is real UTC and the zone becomes tz_quarters, MANUAL. No
// automatic source moves either of them until the next restart. In the
// current firmware the epoch is the local time typed, with zone 0. false,
// and nothing changes, for a zone out of range or a time out of the window.
bool systemClockSetManual(uint32_t epoch_utc, int tz_quarters);

Proto_TimeSource systemClockSource(void);

// Unix time, UTC; 0 while nothing has set the clock.
uint32_t systemClockNowEpoch(void);

// The clock kept across a restart (finding PRB-80, component incunest_dc_clock).
//
// systemClockKeepRestore() runs once at start-up, before anything reads or
// sets the clock: after a restart that is not a loss of power it gives back
// the time, its rank and the time zone the motherBoard had. Returns true if
// it did. systemClockKeepSave() writes the record; the communication task
// calls it with every CTRL,TIME broadcast (10 s), and the setters call it
// when the clock changes.
bool systemClockKeepRestore(void);
void systemClockKeepSave(void);

// What the restore at start-up found ("restored", "power_lost", ...) and how
// old the record was, for the log and /debug/state.
const char *systemClockKeepResult(void);
uint32_t systemClockKeepAgeMs(void);
