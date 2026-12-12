/*
 * BQ25730 battery charger, on the primary I2C bus.
 *
 * Step A4 of E1.2: identification, status and its ADC. The only register
 * written is ADCOption, which turns its converter on (the value of the current
 * firmware); nothing of the charging configuration is touched until B5.
 */
#pragma once

#include <cstdint>

#include "charger_adc.h"

constexpr uint8_t BQ25730_MFR_ID_EXPECTED = 0x40;
constexpr uint8_t BQ25730_DEV_ID_EXPECTED = 0xD5;
constexpr uint16_t BQ25730_STAT_AC_STAT   = 1u << 15; // input source present

bool bq25730ReadIds(uint8_t *manufacturer, uint8_t *device);
bool bq25730ReadChargerStatus(uint16_t *status);

// Sets ADCOption to kChargerAdcOption if it holds something else. *written
// says whether it had to. false if the chip did not answer.
bool bq25730EnsureAdc(bool *written);

// Status and the five ADC registers in one go. false on any I2C error.
bool bq25730ReadRegisters(ChargerRegisters *regs);
