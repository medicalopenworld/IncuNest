/*
 * BQ25730 battery charger, on the primary I2C bus.
 *
 * Step A4 of E1.2 brought identification, status and the ADC; block B5, the
 * charging configuration (charger_config.h) and the three values that change
 * while it charges. What is written and when is decided by ChargerSupervisor
 * (charger_supervisor.h); this only talks to the chip.
 *
 * Only one task may call the functions that write (the sensors task).
 */
#pragma once

#include <cstdint>

#include "charger_adc.h"
#include "charger_config.h"

constexpr uint8_t BQ25730_MFR_ID_EXPECTED = 0x40;
constexpr uint8_t BQ25730_DEV_ID_EXPECTED = 0xD5;
constexpr uint16_t BQ25730_STAT_AC_STAT   = 1u << 15; // input source present

bool bq25730ReadIds(uint8_t *manufacturer, uint8_t *device);
bool bq25730ReadChargerStatus(uint16_t *status);

// Status and the five ADC registers in one go. false on any I2C error.
bool bq25730ReadRegisters(ChargerRegisters *regs);

// What a configuration did, for the log and the bench.
struct ChargerConfigReport {
  bool answered;       // the chip answered its identification
  uint8_t manufacturer;
  uint8_t device;
  uint8_t written;     // registers written and read back
  int8_t failed_at;    // index (charger_config.h) of the register that did not answer, -1 if none
  uint16_t differing;  // bit i: register i read back different from what was written
  bool fatal;          // one of those differences means "not configured"
  uint16_t readback[kChargerConfigWrites];
};

// Writes the whole configuration of the V19, reading every register back.
// true if every register answered and no difference is a fatal one.
bool bq25730Configure(ChargerConfigReport *report);

// CHRG_INHIBIT of ChargeOption0, leaving the other bits as they are. true if
// the bit reads back as asked.
bool bq25730SetChargeInhibit(bool inhibit);

// true if the chip took the write. *readback (optional) gets the register as
// it reads afterwards, 0xFFFF if it could not be read.
bool bq25730SetChargeCurrent(uint16_t ma, uint16_t *readback = nullptr);
bool bq25730SetChargeVoltage(uint16_t mv, uint16_t *readback = nullptr);

// Time (esp_log_timestamp) of the last write to the chip, 0 if none. CHRG_OK
// drops for about 750 ms when the charge voltage is written with the mains
// present, so the pin is not looked at for a while after a write
// (mains_pin_usable() of mains_detector.h).
uint32_t bq25730LastWriteMs(void);
