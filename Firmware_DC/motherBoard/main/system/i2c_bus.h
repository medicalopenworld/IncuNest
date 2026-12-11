/*
 * Primary I2C bus of the motherBoard V19 (IO47 SDA, IO48 SCL): the two
 * INA3221 current monitors, the ADS1110 of the skin probe, the BQ25730
 * charger and the external SHT4x. Addresses in config/board.h.
 *
 * Transfers run at 10 kHz, as in the current firmware. Calls may come from
 * any task: the ESP-IDF driver takes the bus for each transfer.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

// Installs the bus. Call once at start-up, before any other function here.
esp_err_t i2cMainInit(void);

// true if a device answers at this 7-bit address.
bool i2cMainProbe(uint8_t address);

// Fills found[] with the addresses that answer (0x08..0x77), in ascending
// order, and returns how many there are (at most max).
size_t i2cMainScan(uint8_t *found, size_t max);

esp_err_t i2cMainWrite(uint8_t address, const uint8_t *data, size_t len);
esp_err_t i2cMainRead(uint8_t address, uint8_t *data, size_t len);
// Write followed by a read with a repeated start (register read).
esp_err_t i2cMainWriteRead(uint8_t address, const uint8_t *out, size_t out_len, uint8_t *in,
                           size_t in_len);
