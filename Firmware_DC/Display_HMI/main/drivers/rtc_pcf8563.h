/*
 * PCF8563 real-time clock of the display board (I2C 0x51): the only part of
 * the unit that keeps the time with the power off.
 *
 * Stage E1.1: read only. Writing the time the motherBoard broadcasts arrives
 * when the board has a time source better than this chip.
 */
#pragma once

#include <cstdint>

// Reads the time as a UTC epoch. false if the chip does not answer or its
// content cannot be trusted (see pcf8563DecodeTime).
bool rtcRead(uint32_t *out_epoch);
