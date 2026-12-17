#include "drivers/ina3221.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "system/i2c_bus.h"

namespace {

constexpr uint8_t kRegConfig         = 0x00;
constexpr uint8_t kRegShunt1         = 0x01; // channel n: 0x01 + 2 * n
constexpr uint8_t kRegBus1           = 0x02; // channel n: 0x02 + 2 * n
constexpr uint8_t kRegManufacturerId = 0xFE;
constexpr uint8_t kRegDieId          = 0xFF;

constexpr uint16_t kManufacturerId = 0x5449; // "TI"
constexpr uint16_t kDieId          = 0x3220;

constexpr uint16_t kConfigReset = 0x8000;
// CH1..CH3 enabled, 128 averages, bus 1.1 ms (reset value), shunt 140 us,
// shunt and bus continuous: what the current firmware ends up with.
constexpr uint16_t kConfig = 0x7000 | (4u << 9) | (4u << 6) | (0u << 3) | 7u;

constexpr float kShuntLsbMicrovolts = 5.0f; // of the register as read (40 uV per count, 3 bits to the left)

bool readRegister(uint8_t address, uint8_t reg, uint16_t *value)
{
  uint8_t in[2] = {0, 0};
  if (i2cBusWriteRead(I2cBus::Main, address, &reg, 1, in, sizeof(in)) != ESP_OK) {
    return false;
  }
  *value = static_cast<uint16_t>((in[0] << 8) | in[1]); // big-endian
  return true;
}

bool writeRegister(uint8_t address, uint8_t reg, uint16_t value)
{
  const uint8_t out[3] = {reg, static_cast<uint8_t>(value >> 8), static_cast<uint8_t>(value)};
  return i2cBusWrite(I2cBus::Main, address, out, sizeof(out)) == ESP_OK;
}

} // namespace

bool ina3221Init(const Ina3221 &dev)
{
  uint16_t manufacturer = 0;
  uint16_t die          = 0;
  if (!readRegister(dev.address, kRegManufacturerId, &manufacturer) ||
      !readRegister(dev.address, kRegDieId, &die) || manufacturer != kManufacturerId ||
      die != kDieId) {
    return false;
  }
  if (!writeRegister(dev.address, kRegConfig, kConfigReset)) {
    return false;
  }
  vTaskDelay(pdMS_TO_TICKS(2));
  return writeRegister(dev.address, kRegConfig, kConfig);
}

bool ina3221BusVolts(const Ina3221 &dev, unsigned channel, float *volts)
{
  uint16_t raw = 0;
  if (channel > 2 || !readRegister(dev.address, static_cast<uint8_t>(kRegBus1 + 2 * channel), &raw)) {
    return false;
  }
  // 8 mV per count, 3 bits to the left: the register reads directly in mV.
  *volts = static_cast<float>(static_cast<int16_t>(raw)) / 1000.0f;
  return true;
}

bool ina3221Amps(const Ina3221 &dev, unsigned channel, float *amps)
{
  uint16_t raw = 0;
  if (channel > 2 || dev.shunt_mohm[channel] == 0 ||
      !readRegister(dev.address, static_cast<uint8_t>(kRegShunt1 + 2 * channel), &raw)) {
    return false;
  }
  const float microvolts = static_cast<float>(static_cast<int16_t>(raw)) * kShuntLsbMicrovolts;
  *amps = microvolts / static_cast<float>(dev.shunt_mohm[channel]) / 1000.0f;
  return true;
}
