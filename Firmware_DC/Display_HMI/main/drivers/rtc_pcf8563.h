/*
 * PCF8563 real-time clock of the display board (I2C 0x51): the only part of
 * the unit that keeps the time with the power off.
 *
 * Read at start to offer the board a time; written with the time the board
 * broadcasts when that is worth it (rtcShouldWrite of disp_rtc.h, stage D6).
 */
#pragma once

#include <cstdint>

// Reads the time as a UTC epoch. false if the chip does not answer or its
// content cannot be trusted (see pcf8563DecodeTime).
bool rtcRead(uint32_t *out_epoch);

// Writes a UTC epoch and makes sure the counter runs. false if the epoch
// cannot be held by the chip (nothing is written) or the bus fails. Called
// from the store task only (system/settings_store.h).
bool rtcWrite(uint32_t epoch);
