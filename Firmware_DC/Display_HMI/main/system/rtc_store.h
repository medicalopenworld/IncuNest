/*
 * Time zone stored next to the RTC. The PCF8563 keeps the instant and nothing
 * else, so the current firmware stores in NVS (namespace "hmi_cfg", key
 * "rtc_tz") one word with the time-zone offset, where it came from and the
 * rank of the source of the time written to the chip.
 *
 * Stage E1.1: read only.
 */
#pragma once

#include <cstdint>

#include "protocol.h"

struct RtcStoredTz {
  int8_t tzQuarters;    // PROTO_TZ_QUARTERS_MIN..PROTO_TZ_QUARTERS_MAX
  uint8_t tzSource;     // TzSource
  Proto_TimeSource src; // rank of the source of the epoch written to the chip
};

// Unpacks the stored word. Returns false, leaving out as "not known" (all
// zero), for an empty word or one with a field out of range: a corrupt NVS
// must not produce a plausible but false time zone.
bool rtcStoreUnpack(uint32_t word, RtcStoredTz *out);

// Reads the word from NVS. "Not known" if there is none.
RtcStoredTz rtcStoreLoad(void);
