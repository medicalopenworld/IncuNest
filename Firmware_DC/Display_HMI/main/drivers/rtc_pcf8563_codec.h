/*
 * Time registers of the PCF8563, without I2C: the part of the RTC that can be
 * checked without the chip.
 *
 * Seven consecutive registers from 0x02:
 *   0x02 VL_seconds      bit 7 = VL, bits 6-0 = seconds BCD
 *   0x03 minutes         bits 6-0 BCD
 *   0x04 hours           bits 5-0 BCD
 *   0x05 days            bits 5-0 BCD
 *   0x06 weekdays        not used
 *   0x07 century_months  bit 7 = century (ignored), bits 4-0 = month BCD
 *   0x08 years           two BCD digits, read as 2000 + YY
 */
#pragma once

#include <cstdint>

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
