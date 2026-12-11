/*
 * ADS1110 16-bit I2C ADC, used at 14 bits for the skin temperature probe.
 * Same use as in the current firmware: one single-shot conversion per reading.
 */
#pragma once

#include <cstdint>

// Starts one conversion (14 bits, 60 SPS, gain 1) and waits for its result.
// *millivolts is the differential input, 0.25 mV per count; *saturated tells
// that the input is at or above full scale (2.048 V): probe unplugged, or
// colder than the range of the circuit. Returns false on an I2C error or if
// the conversion does not finish in 100 ms.
bool ads1110ReadSingleShot(uint8_t address, float *millivolts, bool *saturated);
