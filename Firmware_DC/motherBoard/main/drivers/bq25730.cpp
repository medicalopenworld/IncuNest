#include "drivers/bq25730.h"

#include "config/board.h"
#include "system/i2c_bus.h"

namespace {

constexpr uint8_t kRegChargerStatus = 0x20; // 16 bits, low byte first
constexpr uint8_t kRegManufacturerId = 0x2E;
constexpr uint8_t kRegDeviceId       = 0x2F;

} // namespace

bool bq25730ReadIds(uint8_t *manufacturer, uint8_t *device)
{
  return i2cBusWriteRead(I2cBus::Main, BQ25730_ADDR, &kRegManufacturerId, 1, manufacturer, 1) == ESP_OK &&
         i2cBusWriteRead(I2cBus::Main, BQ25730_ADDR, &kRegDeviceId, 1, device, 1) == ESP_OK;
}

bool bq25730ReadChargerStatus(uint16_t *status)
{
  uint8_t in[2] = {0, 0};
  if (i2cBusWriteRead(I2cBus::Main, BQ25730_ADDR, &kRegChargerStatus, 1, in, sizeof(in)) != ESP_OK) {
    return false;
  }
  *status = static_cast<uint16_t>(in[0] | (in[1] << 8));
  return true;
}
