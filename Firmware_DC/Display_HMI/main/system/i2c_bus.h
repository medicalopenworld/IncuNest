/*
 * I2C bus of the display board (IO15 SDA, IO16 SCL, 400 kHz): GT911 touch
 * controller, board microcontroller (backlight, buzzer) and PCF8563 RTC.
 *
 * Calls may come from any task: the ESP-IDF driver takes the bus for each
 * transfer.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "esp_err.h"

esp_err_t i2cBusInit(void);

// true if a device answers at this 7-bit address.
bool i2cBusProbe(uint8_t address);

esp_err_t i2cBusWrite(uint8_t address, const uint8_t *data, size_t len);
// Write followed by a read with a repeated start (register read).
esp_err_t i2cBusWriteRead(uint8_t address, const uint8_t *out, size_t out_len, uint8_t *in,
                          size_t in_len);
