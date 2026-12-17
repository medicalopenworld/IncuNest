/*
 * The RTC of the display without its chip (stage D6): the time registers of
 * the PCF8563, the word kept in NVS next to it, and when the chip is written.
 * Pure logic, tested on a PC (test_dc_disp_rtc); ported from
 * Firmware/Display_HMI/src/drivers (rtc_pcf8563_codec, rtc_store,
 * rtc_write_policy), with the same behaviour.
 *
 * Seven consecutive registers from 0x02:
 *   0x02 VL_seconds      bit 7 = VL, bits 6-0 = seconds BCD
 *   0x03 minutes         bits 6-0 BCD
 *   0x04 hours           bits 5-0 BCD
 *   0x05 days            bits 5-0 BCD
 *   0x06 weekdays        written (0 = Sunday), not read
 *   0x07 century_months  bit 7 = century (ignored), bits 4-0 = month BCD
 *   0x08 years           two BCD digits, read as 2000 + YY
 */
#pragma once

#include <cstdint>

// Its COMM_STATUS_* macros have the names of enumerators of control_types.h:
// a file that needs both reads control_types.h first.
#include "protocol.h"

constexpr uint8_t PCF8563_I2C_ADDR       = 0x51;
constexpr uint8_t PCF8563_TIME_REG_FIRST = 0x02;
constexpr int PCF8563_TIME_REG_COUNT     = 7;

// Converts the seven registers into a UTC epoch. Returns false, leaving
// out_epoch alone, when the content cannot be trusted:
//  - VL set: the oscillator stopped or the cell voltage dropped. The chip
//    goes on counting and returns plausible digits that mean nothing.
//  - a BCD nibble above 9 (a noisy bus returns 0xFF), or a date that does
//    not exist;
//  - an epoch outside [PROTO_EPOCH_MIN, PROTO_EPOCH_MAX).
bool pcf8563DecodeTime(const uint8_t regs[PCF8563_TIME_REG_COUNT], uint32_t *out_epoch);

// Fills the seven registers for a UTC epoch: VL cleared (writing declares the
// time valid), century bit 0. false, leaving regs alone, for an epoch outside
// [PROTO_EPOCH_MIN, PROTO_EPOCH_MAX): the two-digit year cannot hold it, and
// it is refused before the chip is touched.
bool pcf8563EncodeTime(uint32_t epoch, uint8_t regs[PCF8563_TIME_REG_COUNT]);

// --- The word kept in NVS next to the chip ------------------------------------
//
// The PCF8563 keeps the instant and nothing else, so the display stores in NVS
// (namespace "hmi_cfg", key "rtc_tz", u32) one word with the time-zone offset,
// where it came from and the rank of the source of the time written to the
// chip. One key for the three fields on purpose: NVS is not transactional.

struct RtcStoredTz {
  int8_t tzQuarters;    // PROTO_TZ_QUARTERS_MIN..PROTO_TZ_QUARTERS_MAX
  uint8_t tzSource;     // TzSource
  Proto_TimeSource src; // rank of the source of the epoch written to the chip
};

constexpr uint32_t kRtcStoreEmpty = 0;

// Packs the three fields. Never kRtcStoreEmpty for a non-null tz: bit 16 says
// "something is written here" (UTC-12 with unknown sources would pack as 0).
uint32_t rtcStorePack(const RtcStoredTz *tz);

// Unpacks the stored word. Returns false, leaving out as "not known" (all
// zero), for an empty word or one with a field out of range: a corrupt NVS
// must not produce a plausible but false time zone.
bool rtcStoreUnpack(uint32_t word, RtcStoredTz *out);

// --- When the chip is written ---------------------------------------------------

// Two clocks that agree within this are the same time: a write is not worth
// it (and every write stops the counter of the chip for an instant).
constexpr uint32_t kRtcWriteDriftToleranceS = 2;

// Whether the time the board broadcasts (incoming_epoch, of rank
// incoming_src) is written to the chip, which holds rtc_epoch (0: nothing
// valid) written from a source of rank stored_src:
//   - never an epoch outside the window, nor one of unknown rank;
//   - a better source always, a worse one never;
//   - the same rank only into an empty chip or past the tolerance;
//   - NTP over a chip marked MANUAL is compared as NTP over NTP: the board
//     never broadcasts NTP while a manual time rules, so that manual time has
//     expired (a typed time must not be sown for weeks).
bool rtcShouldWrite(uint32_t incoming_epoch, Proto_TimeSource incoming_src, uint32_t rtc_epoch,
                    Proto_TimeSource stored_src);
