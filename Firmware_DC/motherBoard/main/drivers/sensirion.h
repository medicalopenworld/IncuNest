/*
 * Sensirion sensors: STS3x (temperature) and SHTC3 (temperature and relative
 * humidity) of the air-sensor board, and the external SHT4x (ambient).
 * Replace the Sensirion, SparkFun and Adafruit Arduino libraries. Every
 * reading is checked with the CRC the sensor sends.
 */
#pragma once

#include <cstdint>

#include "system/i2c_bus.h"

// Why the last failed reading of this driver failed: the step, the error of
// the I2C transfer (0 with a bad CRC) and the bytes read. For the log; the
// readings themselves do not use it.
enum class SensirionStep : uint8_t { None, Wake, Command, Read, Crc };
struct SensirionFault {
  SensirionStep step;
  int err;
  uint8_t raw[6];
};
SensirionFault sensirionLastFault(void);

// One single-shot measurement, high repeatability, as in the current firmware.
bool sts3xRead(I2cBus bus, uint8_t address, float *celsius);

// true if the chip at the SHTC3 address identifies itself as an SHTC3.
bool shtc3Detect(I2cBus bus);

// Wakes the sensor up, measures and puts it back to sleep.
bool shtc3Read(I2cBus bus, float *celsius, float *humidity_pct);

// One measurement, high precision, heater off, as the current firmware sets
// it. Humidity clamped to 0..100 % (the formula of the data sheet goes from
// -6 to 119 %). false on an I2C error or a bad CRC: nothing is written then.
bool sht4xRead(I2cBus bus, uint8_t address, float *celsius, float *humidity_pct);
