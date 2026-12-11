/*
 * I2C buses of the motherBoard V19.
 *
 *   Main:      IO47 SDA, IO48 SCL. The two INA3221 current monitors, the
 *              ADS1110 of the skin probe, the BQ25730 charger and the
 *              external SHT4x. Addresses in config/board.h.
 *   AirSensor: IO20 SDA, IO19 SCL, on connector J14. The air-sensor board
 *              (STS35 + SHTC3). The same two pads are the USB port of the
 *              ESP32-S3: while this bus is installed there is no USB on J14.
 *
 * Transfers run at 10 kHz, as in the current firmware. Calls may come from
 * any task: the ESP-IDF driver takes the bus for each transfer.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

enum class I2cBus { Main, AirSensor };

// Installs the bus. Call before any other function on that bus.
esp_err_t i2cBusInit(I2cBus bus);

// Removes the AirSensor bus and gives its pads back to the USB port.
void i2cBusReleaseAirSensor(void);

// true if a device answers at this 7-bit address.
bool i2cBusProbe(I2cBus bus, uint8_t address);

// Fills found[] with the addresses that answer (0x08..0x77), in ascending
// order, and returns how many there are (at most max).
size_t i2cBusScan(I2cBus bus, uint8_t *found, size_t max);

esp_err_t i2cBusWrite(I2cBus bus, uint8_t address, const uint8_t *data, size_t len);
esp_err_t i2cBusRead(I2cBus bus, uint8_t address, uint8_t *data, size_t len);
// Write followed by a read with a repeated start (register read).
esp_err_t i2cBusWriteRead(I2cBus bus, uint8_t address, const uint8_t *out, size_t out_len,
                          uint8_t *in, size_t in_len);
