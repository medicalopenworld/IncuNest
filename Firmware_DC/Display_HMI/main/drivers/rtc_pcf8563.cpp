#include "drivers/rtc_pcf8563.h"

#include "drivers/rtc_pcf8563_codec.h"
#include "system/i2c_bus.h"

namespace {

bool readRaw(uint8_t regs[PCF8563_TIME_REG_COUNT])
{
  const uint8_t first = PCF8563_TIME_REG_FIRST;
  return i2cBusWriteRead(PCF8563_I2C_ADDR, &first, 1, regs, PCF8563_TIME_REG_COUNT) == ESP_OK;
}

} // namespace

bool rtcRead(uint32_t *out_epoch)
{
  if (out_epoch == nullptr) {
    return false;
  }
  uint8_t first[PCF8563_TIME_REG_COUNT]  = {};
  uint8_t second[PCF8563_TIME_REG_COUNT] = {};
  // The registers are read from the running counter: a read can straddle an
  // increment and return the new minute with the old second. If the second
  // changed between two reads the first one is not trusted; the second read
  // cannot straddle the same increment.
  if (!readRaw(first) || !readRaw(second)) {
    return false;
  }
  return pcf8563DecodeTime((first[0] == second[0]) ? first : second, out_epoch);
}
