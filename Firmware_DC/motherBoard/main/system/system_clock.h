/*
 * Wall clock of the motherBoard. The motherBoard is the only authority on the
 * time of the device: the display only offers what its RTC kept and shows
 * what is broadcast to it (PROTOCOL.md, CTRL,TIME).
 *
 * So far the only source is the RTC of the display. NTP, the mobile network
 * and the manual setting arrive with their stages.
 */
#pragma once

#include <cstdint>

#include "protocol.h"

// Sets the clock if `source` ranks at least as high as the one that set it
// before and the epoch is a plausible date. true if the clock was set.
bool systemClockSet(uint32_t epoch_utc, Proto_TimeSource source);

Proto_TimeSource systemClockSource(void);

// Unix time, UTC; 0 while nothing has set the clock.
uint32_t systemClockNowEpoch(void);

// Time-zone offset, kept apart from the clock: it never alters an epoch.
void tz_source_set(int quarters, TzSource origin);
int tz_source_quarters(void);
TzSource tz_source_origin(void);
