/*
 * Configuration of the BQ25730 charger of the motherBoard V19 (block B5 of
 * E1.2): which value goes to which register, as bq_configure_chip() of the
 * current firmware writes it (Firmware/motherBoard/src/drivers/BQ25730.cpp),
 * with the same constants (BQ25730.h) and in the same order.
 *
 * The battery is a 12 V lead-acid one: absorption at 14.4 V, float at
 * 13.648 V, 1.92 A of charge. The adapter is a 24 V one.
 */
#pragma once

#include <cstddef>
#include <cstdint>

namespace charger_reg {
inline constexpr uint8_t kChargeOption0   = 0x00;
inline constexpr uint8_t kChargeCurrent   = 0x02;
inline constexpr uint8_t kMaxChargeVoltage = 0x04;
inline constexpr uint8_t kInputVoltage    = 0x0A; // VINDPM
inline constexpr uint8_t kVsysMin         = 0x0C;
inline constexpr uint8_t kIinHost         = 0x0E;
inline constexpr uint8_t kChargeOption1   = 0x30;
inline constexpr uint8_t kChargeOption2   = 0x32;
inline constexpr uint8_t kChargeOption3   = 0x34;
inline constexpr uint8_t kAdcOption       = 0x3A;
} // namespace charger_reg

// Bits of ChargeOption0.
inline constexpr uint16_t kChargeOption0LowPower   = 1u << 15; // EN_LWPWR: converter and ADC off without input
inline constexpr uint16_t kChargeOption0Pwm400kHz  = 1u << 9;  // 0 = 800 kHz, 1 = 400 kHz
inline constexpr uint16_t kChargeOption0Inhibit    = 1u << 0;  // CHRG_INHIBIT

// ChargeOption0 of the V19: EN_OOA, LOW_PTM_RIPPLE, IBAT_GAIN, EN_LDO and
// EN_IIN_DPM set; PWM at 800 kHz (the compensation and the inductor of the
// V19 are for that frequency); low power mode off, so that the ADC measures
// on battery; watchdog off (no host keeps feeding it); charge not inhibited.
// The boards before the V19 used 0x070E, the same with 400 kHz.
inline constexpr uint16_t kChargeOption0V19 = 0x050E;
// EN_IBAT, input and battery shunts of 5 mOhm.
inline constexpr uint16_t kChargeOption1V19 = 0x8C00;
inline constexpr uint16_t kChargeOption2V19 = 0x0000;
// IL_AVG = 15 A. With 6 A (the value 0) the converter could not feed the
// heater at full power and the rest came out of the battery, mains present.
inline constexpr uint16_t kChargeOption3V19 = 0x0010;

inline constexpr uint16_t kChargerIinLimitMa   = 8000;  // BQ25730_IIN_LIMIT_MA, V19
inline constexpr uint16_t kChargerVindpmMv     = 12544; // BQ25730_VINDPM_MV, V19
inline constexpr uint16_t kChargerVsysMinMv    = 11000; // BQ25730_VSYS_MIN_MV
inline constexpr uint16_t kChargerChargeMa     = 1920;  // BQ25730_ICHG_MA
inline constexpr uint16_t kChargerAbsorptionMv = 14400; // BQ25730_VCHARGE_ABSORPTION_MV
inline constexpr uint16_t kChargerFloatMv      = 13648; // BQ25730_VCHARGE_FLOAT_MV
// Absorption ends when the charge current stays below this for this long.
inline constexpr uint16_t kChargerTermMa       = 320;   // BQ25730_ICHG_TERM_MA
inline constexpr uint32_t kChargerTermHoldMs   = 60000;

// Register codes. Shunts of 5 mOhm, the ones on the board.
uint16_t chargerChargeCurrentReg(uint16_t ma); // 128 mA a step, bits 12..6
uint16_t chargerChargeVoltageReg(uint16_t mv); // 16 mV a step, bits 14..4
uint16_t chargerVindpmReg(uint16_t mv);        // 64 mV a step from 3200 mV, bits 13..6
uint16_t chargerVsysMinReg(uint16_t mv);       // 100 mV a step from 1000 mV, bits 15..8
uint16_t chargerIinHostReg(uint16_t ma);       // 100 mA a step from 100 mA, bits 14..8

struct ChargerRegisterWrite {
  uint8_t reg;
  uint16_t value;
  // Bits compared when the register is read back. A difference is reported.
  uint16_t mask;
  // Bits that, if they differ, mean the charger is NOT configured. Only the
  // PWM frequency today, as in the current firmware: at 400 kHz the loop of
  // the V19 is not verified.
  uint16_t fatal_mask;
  const char *name;
};

inline constexpr size_t kChargerConfigWrites = 10;

// The configuration of the V19, in the order it is written.
void chargerConfigV19(ChargerRegisterWrite out[kChargerConfigWrites]);
