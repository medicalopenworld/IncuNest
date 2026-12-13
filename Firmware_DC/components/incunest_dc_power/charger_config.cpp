#include "charger_config.h"

#include "charger_adc.h"

uint16_t chargerChargeCurrentReg(uint16_t ma)
{
  return static_cast<uint16_t>(((ma / 128u) & 0x7Fu) << 6);
}

uint16_t chargerChargeVoltageReg(uint16_t mv)
{
  return static_cast<uint16_t>(((mv / 16u) & 0x7FFu) << 4);
}

uint16_t chargerVindpmReg(uint16_t mv)
{
  if (mv < 3200u) {
    mv = 3200u;
  }
  return static_cast<uint16_t>((((mv - 3200u) / 64u) & 0xFFu) << 6);
}

uint16_t chargerVsysMinReg(uint16_t mv)
{
  if (mv < 1000u) {
    mv = 1000u;
  }
  return static_cast<uint16_t>((((mv - 1000u) / 100u) & 0xFFu) << 8);
}

uint16_t chargerIinHostReg(uint16_t ma)
{
  if (ma < 100u) {
    ma = 100u;
  }
  return static_cast<uint16_t>((((ma / 100u) - 1u) & 0x7Fu) << 8);
}

void chargerConfigV19(ChargerRegisterWrite out[kChargerConfigWrites])
{
  using namespace charger_reg;
  const ChargerRegisterWrite list[kChargerConfigWrites] = {
      {kChargeOption0, kChargeOption0V19, 0xFFFF, kChargeOption0Pwm400kHz, "ChargeOption0"},
      {kChargeOption1, kChargeOption1V19, 0xFFFF, 0, "ChargeOption1"},
      {kChargeOption2, kChargeOption2V19, 0xFFFF, 0, "ChargeOption2"},
      {kChargeOption3, kChargeOption3V19, 0xFFFF, 0, "ChargeOption3"},
      {kAdcOption, kChargerAdcOption, 0xFFFF, 0, "ADCOption"},
      {kIinHost, chargerIinHostReg(kChargerIinLimitMa), 0x7F00, 0, "IIN_HOST"},
      {kInputVoltage, chargerVindpmReg(kChargerVindpmMv), 0x3FC0, 0, "VINDPM"},
      {kVsysMin, chargerVsysMinReg(kChargerVsysMinMv), 0xFF00, 0, "VSYS_MIN"},
      {kChargeCurrent, chargerChargeCurrentReg(kChargerChargeMa), 0x1FC0, 0, "ChargeCurrent"},
      {kMaxChargeVoltage, chargerChargeVoltageReg(kChargerAbsorptionMv), 0x7FF0, 0,
       "MaxChargeVoltage"},
  };
  for (size_t i = 0; i < kChargerConfigWrites; i++) {
    out[i] = list[i];
  }
}
