#include "drivers/bq25730.h"

#include "esp_log.h"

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

bool readReg16(uint8_t reg, uint16_t *value)
{
  uint8_t in[2] = {0, 0};
  if (i2cBusWriteRead(I2cBus::Main, BQ25730_ADDR, &reg, 1, in, sizeof(in)) != ESP_OK) {
    return false;
  }
  *value = static_cast<uint16_t>(in[0] | (in[1] << 8));
  return true;
}

volatile uint32_t s_last_write_ms = 0;

void stampWrite(void)
{
  const uint32_t now = esp_log_timestamp();
  s_last_write_ms    = (now != 0) ? now : 1;
}

// The time is taken before and after: the write itself takes a few ms at
// 10 kHz, and the pin may drop from its first byte.
bool writeReg16(uint8_t reg, uint16_t value)
{
  const uint8_t out[3] = {reg, static_cast<uint8_t>(value & 0xFF), static_cast<uint8_t>(value >> 8)};
  stampWrite();
  const bool ok = i2cBusWrite(I2cBus::Main, BQ25730_ADDR, out, sizeof(out)) == ESP_OK;
  stampWrite();
  return ok;
}

bool writeAndReadBack(uint8_t reg, uint16_t value, uint16_t *readback)
{
  if (!writeReg16(reg, value)) {
    return false;
  }
  if (readback != nullptr && !readReg16(reg, readback)) {
    *readback = 0xFFFF;
  }
  return true;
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

bool bq25730ReadRegisters(ChargerRegisters *regs)
{
  return readReg16(kRegChargerStatus, &regs->status) &&
         readReg16(kRegAdcVbusPsys, &regs->vbus_psys) && readReg16(kRegAdcIbat, &regs->ibat) &&
         readReg16(kRegAdcIbusCmpin, &regs->ibus_cmpin) &&
         readReg16(kRegAdcVsysVbat, &regs->vsys_vbat);
}

bool bq25730Configure(ChargerConfigReport *report)
{
  *report           = {};
  report->failed_at = -1;
  if (!bq25730ReadIds(&report->manufacturer, &report->device)) {
    return false;
  }
  report->answered = true;

  ChargerRegisterWrite writes[kChargerConfigWrites];
  chargerConfigV19(writes);
  for (size_t i = 0; i < kChargerConfigWrites; i++) {
    const ChargerRegisterWrite &w = writes[i];
    uint16_t back                 = 0;
    if (!writeReg16(w.reg, w.value) || !readReg16(w.reg, &back)) {
      report->failed_at = static_cast<int8_t>(i);
      return false;
    }
    report->written++;
    report->readback[i] = back;
    const uint16_t diff = static_cast<uint16_t>(back ^ w.value);
    if ((diff & w.mask) != 0) {
      report->differing |= static_cast<uint16_t>(1u << i);
    }
    // Nothing else is written on a converter that may be at the wrong
    // frequency, as in the current firmware.
    if ((diff & w.fatal_mask) != 0) {
      report->fatal = true;
      return false;
    }
  }
  return true;
}

bool bq25730SetChargeInhibit(bool inhibit)
{
  uint16_t option = 0;
  if (!readReg16(charger_reg::kChargeOption0, &option)) {
    return false;
  }
  const uint16_t want = inhibit ? static_cast<uint16_t>(option | kChargeOption0Inhibit)
                                : static_cast<uint16_t>(option & ~kChargeOption0Inhibit);
  if (want != option && !writeReg16(charger_reg::kChargeOption0, want)) {
    return false;
  }
  uint16_t back = 0;
  return readReg16(charger_reg::kChargeOption0, &back) &&
         ((back & kChargeOption0Inhibit) != 0) == inhibit;
}

bool bq25730SetChargeCurrent(uint16_t ma, uint16_t *readback)
{
  return writeAndReadBack(charger_reg::kChargeCurrent, chargerChargeCurrentReg(ma), readback);
}

bool bq25730SetChargeVoltage(uint16_t mv, uint16_t *readback)
{
  return writeAndReadBack(charger_reg::kMaxChargeVoltage, chargerChargeVoltageReg(mv), readback);
}

uint32_t bq25730LastWriteMs(void) { return s_last_write_ms; }
