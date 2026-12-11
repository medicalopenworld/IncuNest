/*
 * BQ25730 battery charger, on the primary I2C bus.
 *
 * Stage E1.1: identification and status only, nothing is written to the chip.
 * Its configuration, its ADC and the charging policy arrive with the clinical
 * function (stage E1.2).
 */
#pragma once

#include <cstdint>

constexpr uint8_t BQ25730_MFR_ID_EXPECTED = 0x40;
constexpr uint8_t BQ25730_DEV_ID_EXPECTED = 0xD5;
constexpr uint16_t BQ25730_STAT_AC_STAT   = 1u << 15; // input source present

bool bq25730ReadIds(uint8_t *manufacturer, uint8_t *device);
bool bq25730ReadChargerStatus(uint16_t *status);
