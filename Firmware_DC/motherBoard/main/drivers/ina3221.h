/*
 * INA3221 three-channel current and bus-voltage monitor, on the primary I2C
 * bus. Replaces the Beastdevices_INA3221 Arduino library; same configuration
 * and the same conversions as the current firmware.
 *
 * Unlike that library, every read reports whether the transfer worked.
 */
#pragma once

#include <cstdint>

struct Ina3221 {
  uint8_t address;        // 7-bit I2C address
  uint16_t shunt_mohm[3]; // shunt resistor of channels 1..3, in milliohms
};

// Checks the identity of the chip, resets it and sets the conversion mode
// (all three channels, continuous, shunt 140 us, 128 averages). The first
// readings are valid about 0.5 s later.
bool ina3221Init(const Ina3221 &dev);

// channel: 0..2 for channels 1..3 of the chip.
bool ina3221BusVolts(const Ina3221 &dev, unsigned channel, float *volts);
bool ina3221Amps(const Ina3221 &dev, unsigned channel, float *amps);
