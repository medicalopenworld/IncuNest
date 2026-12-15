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

#include "disp_rtc.h" // RtcStoredTz, rtcStoreUnpack

// Reads the word from NVS. "Not known" if there is none.
RtcStoredTz rtcStoreLoad(void);
