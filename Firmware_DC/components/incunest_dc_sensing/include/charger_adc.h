/*
 * Decoding of the status and ADC registers of the BQ25730 charger, as
 * charge_status() of the current firmware (Firmware/motherBoard/src/drivers/
 * BQ25730.cpp) decodes them:
 *
 *   0x20 ChargerStatus  state bits (AC present, fast/pre-charge, faults)
 *   0x26 high byte      VBUS, 96 mV per step
 *   0x28 high byte      ICHG, 128 mA per step
 *   0x28 low 7 bits     IDCHG, 512 mA per step
 *   0x2A high byte      IIN (IBUS), 100 mA per step
 *   0x2C low byte       VBAT, 64 mV per step + 2880 mV (1S-4S strap)
 *   0x2C high byte      VSYS, 64 mV per step + 2880 mV
 *
 * The current steps are those of a 5 mOhm shunt, the one on the board. The
 * ADC measures the voltage across the shunt, so with a 5 mOhm shunt the step
 * in amperes is the same whatever RSNS_RAC/RSNS_RSR say (with them at 10 mOhm
 * the chip reports half the step for twice the resistance): reading the
 * currents does not depend on the charging configuration (block B5).
 */
#pragma once

#include <cstdint>

enum class ChargerState : uint8_t {
  NoPower,    // no input source
  Absorption, // charging (fast or pre-charge)
  Float,      // input present, not charging: battery full
  Fault,
};

struct ChargerRegisters {
  uint16_t status;    // 0x20
  uint16_t vbus_psys; // 0x26
  uint16_t ibat;      // 0x28
  uint16_t ibus_cmpin;// 0x2A
  uint16_t vsys_vbat; // 0x2C
};

struct ChargerMeasurements {
  uint16_t status;
  ChargerState state;
  bool ac_present;
  bool fast_charging;
  bool pre_charging;
  bool fault;
  uint16_t vbus_mv;
  uint16_t vbat_mv;
  uint16_t vsys_mv;
  uint16_t ichg_ma;
  uint16_t idchg_ma;
  uint16_t iin_ma;
};

ChargerMeasurements chargerDecode(const ChargerRegisters &regs);

const char *chargerStateName(ChargerState state);

// ADCOption (0x3A) of the current firmware: continuous conversion (1 s),
// 3.06 V full scale, VBUS, IIN, IDCHG, ICHG, VSYS and VBAT.
constexpr uint16_t kChargerAdcOption = 0xA05F;
