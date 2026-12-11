/*
 * ADS1110 16-bit I2C ADC, used at 14 bits for the skin temperature probe.
 */
#pragma once

#include <cstdint>

// Runs one single-shot conversion (14 bits, 60 SPS, gain 1) and returns its
// result. *millivolts is the differential input, 0.25 mV per count;
// *saturated tells that the input is at or above full scale (2.048 V): probe
// unplugged, or colder than the range of the circuit. Returns false on an I2C
// error, if the conversion does not finish in 100 ms, or if the chip does not
// report the mode that was asked for.
//
// Difference with the current firmware: it writes 0xC4, which the comments
// there describe as single-shot but is continuous conversion at 60 SPS (the
// single-shot bit is bit 4), and reads the latest result at once. Here the
// conversion is really single-shot and the result is always the one asked for.
bool ads1110ReadSingleShot(uint8_t address, float *millivolts, bool *saturated);
