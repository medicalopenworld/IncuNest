#include "charger_adc.h"

namespace {

constexpr uint16_t kAcStat    = 1u << 15;
constexpr uint16_t kInFastChg = 1u << 10;
constexpr uint16_t kInPreChg  = 1u << 9;
// ACOV, BATOC, ACOC, SYS_OV, SYS_UV, forced latch-off (bits 7..2).
constexpr uint16_t kAnyFault = 0x00FC;

constexpr uint32_t kVbusStepMv  = 96;
constexpr uint32_t kVStepMv     = 64;
constexpr uint32_t kVOffsetMv   = 2880;
constexpr uint32_t kIchgStepMa  = 128;
constexpr uint32_t kIdchgStepMa = 512;
constexpr uint32_t kIinStepMa   = 100;

} // namespace

ChargerMeasurements chargerDecode(const ChargerRegisters &regs)
{
  ChargerMeasurements m = {};
  m.status        = regs.status;
  m.ac_present    = (regs.status & kAcStat) != 0;
  m.fast_charging = (regs.status & kInFastChg) != 0;
  m.pre_charging  = (regs.status & kInPreChg) != 0;
  m.fault         = (regs.status & kAnyFault) != 0;
  if (m.fault) {
    m.state = ChargerState::Fault;
  } else if (!m.ac_present) {
    m.state = ChargerState::NoPower;
  } else if (m.fast_charging || m.pre_charging) {
    m.state = ChargerState::Absorption;
  } else {
    m.state = ChargerState::Float;
  }
  m.vbus_mv  = static_cast<uint16_t>((regs.vbus_psys >> 8) * kVbusStepMv);
  m.vbat_mv  = static_cast<uint16_t>((regs.vsys_vbat & 0xFF) * kVStepMv + kVOffsetMv);
  m.vsys_mv  = static_cast<uint16_t>((regs.vsys_vbat >> 8) * kVStepMv + kVOffsetMv);
  m.ichg_ma  = static_cast<uint16_t>((regs.ibat >> 8) * kIchgStepMa);
  m.idchg_ma = static_cast<uint16_t>((regs.ibat & 0x7F) * kIdchgStepMa);
  m.iin_ma   = static_cast<uint16_t>((regs.ibus_cmpin >> 8) * kIinStepMa);
  return m;
}

const char *chargerStateName(ChargerState state)
{
  switch (state) {
  case ChargerState::NoPower:
    return "no_power";
  case ChargerState::Absorption:
    return "absorption";
  case ChargerState::Float:
    return "float";
  case ChargerState::Fault:
    return "fault";
  }
  return "?";
}
