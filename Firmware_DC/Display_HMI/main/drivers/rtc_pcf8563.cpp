#include "drivers/rtc_pcf8563.h"

#include "disp_rtc.h"
#include "system/i2c_bus.h"

namespace {

bool readRaw(uint8_t regs[PCF8563_TIME_REG_COUNT])
{
  const uint8_t first = PCF8563_TIME_REG_FIRST;
  return i2cBusWriteRead(PCF8563_I2C_ADDR, &first, 1, regs, PCF8563_TIME_REG_COUNT) == ESP_OK;
}

constexpr uint8_t kRegControl1 = 0x00;
constexpr uint8_t kControl1Stop = 0x20;

} // namespace

bool rtcWrite(uint32_t epoch)
{
  uint8_t msg[1 + PCF8563_TIME_REG_COUNT] = {PCF8563_TIME_REG_FIRST};
  if (!pcf8563EncodeTime(epoch, &msg[1])) {
    return false; // not representable: the chip is not touched
  }
  // One message, the address of the first register and the seven bytes: one
  // by one a failure of the bus would leave the chip with half a time.
  if (i2cBusWrite(PCF8563_I2C_ADDR, msg, sizeof(msg)) != ESP_OK) {
    return false;
  }
  // The counter must be running. If something left the STOP bit set the time
  // would stay frozen at what was just written, and nothing would tell: VL
  // stays 0 because the cell is fine. Checked here, the only path that
  // writes the chip.
  const uint8_t reg = kRegControl1;
  uint8_t ctrl1     = 0;
  if (i2cBusWriteRead(PCF8563_I2C_ADDR, &reg, 1, &ctrl1, 1) == ESP_OK && (ctrl1 & kControl1Stop) != 0) {
    const uint8_t clear[2] = {kRegControl1, static_cast<uint8_t>(ctrl1 & ~kControl1Stop)};
    i2cBusWrite(PCF8563_I2C_ADDR, clear, sizeof(clear));
  }
  return true;
}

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
