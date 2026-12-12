#include "drivers/bq25730.h"

#include "config/board.h"
#include "system/i2c_bus.h"

namespace {

constexpr uint8_t kRegChargerStatus  = 0x20; // 16-bit registers, low byte first
constexpr uint8_t kRegAdcVbusPsys    = 0x26;
constexpr uint8_t kRegAdcIbat        = 0x28;
constexpr uint8_t kRegAdcIbusCmpin   = 0x2A;
constexpr uint8_t kRegAdcVsysVbat    = 0x2C;
constexpr uint8_t kRegManufacturerId = 0x2E;
constexpr uint8_t kRegDeviceId       = 0x2F;
constexpr uint8_t kRegAdcOption      = 0x3A;

bool readReg16(uint8_t reg, uint16_t *value)
{
  uint8_t in[2] = {0, 0};
  if (i2cBusWriteRead(I2cBus::Main, BQ25730_ADDR, &reg, 1, in, sizeof(in)) != ESP_OK) {
    return false;
  }
  *value = static_cast<uint16_t>(in[0] | (in[1] << 8));
  return true;
}

bool writeReg16(uint8_t reg, uint16_t value)
{
  const uint8_t out[3] = {reg, static_cast<uint8_t>(value & 0xFF), static_cast<uint8_t>(value >> 8)};
  return i2cBusWrite(I2cBus::Main, BQ25730_ADDR, out, sizeof(out)) == ESP_OK;
}

} // namespace

bool bq25730ReadIds(uint8_t *manufacturer, uint8_t *device)
{
  return i2cBusWriteRead(I2cBus::Main, BQ25730_ADDR, &kRegManufacturerId, 1, manufacturer, 1) == ESP_OK &&
         i2cBusWriteRead(I2cBus::Main, BQ25730_ADDR, &kRegDeviceId, 1, device, 1) == ESP_OK;
}

bool bq25730ReadChargerStatus(uint16_t *status)
{
  return readReg16(kRegChargerStatus, status);
}

bool bq25730EnsureAdc(bool *written)
{
  *written        = false;
  uint16_t option = 0;
  if (!readReg16(kRegAdcOption, &option)) {
    return false;
  }
  if (option == kChargerAdcOption) {
    return true;
  }
  if (!writeReg16(kRegAdcOption, kChargerAdcOption)) {
    return false;
  }
  *written = true;
  return readReg16(kRegAdcOption, &option) && option == kChargerAdcOption;
}

bool bq25730ReadRegisters(ChargerRegisters *regs)
{
  return readReg16(kRegChargerStatus, &regs->status) &&
         readReg16(kRegAdcVbusPsys, &regs->vbus_psys) && readReg16(kRegAdcIbat, &regs->ibat) &&
         readReg16(kRegAdcIbusCmpin, &regs->ibus_cmpin) &&
         readReg16(kRegAdcVsysVbat, &regs->vsys_vbat);
}
