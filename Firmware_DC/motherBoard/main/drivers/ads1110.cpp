#include "drivers/ads1110.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "system/i2c_bus.h"

namespace {

// Configuration register: [7] ST/DRDY, [6:5] 0, [4] SC, [3:2] DR, [1:0] PGA.
constexpr uint8_t kStart      = 0x80; // written: start a conversion; read: 1 = no new result
constexpr uint8_t kSingleShot = 0x10;
constexpr uint8_t kRate60Sps  = 0x04; // 14 bits
constexpr uint8_t kGain1      = 0x00;
constexpr uint8_t kMode       = kSingleShot | kRate60Sps | kGain1;
constexpr uint8_t kModeMask   = 0x1F;

constexpr int16_t kFullScale   = 8191;
constexpr float kLsbMillivolts = 0.25f; // 4096 mV over 16384 counts
constexpr int kConversionMs    = 20;    // 16.7 ms at 60 SPS
constexpr int kPollMs          = 5;
constexpr int kTimeoutMs       = 100;

} // namespace

bool ads1110ReadSingleShot(uint8_t address, float *millivolts, bool *saturated)
{
  const uint8_t command = kStart | kMode;
  if (i2cBusWrite(I2cBus::Main, address, &command, 1) != ESP_OK) {
    return false;
  }
  // Not read before the conversion can be over: until then the chip still
  // holds the previous result, which after power-up is in 16-bit format.
  vTaskDelay(pdMS_TO_TICKS(kConversionMs));
  for (int waited = kConversionMs; waited <= kTimeoutMs; waited += kPollMs) {
    uint8_t in[3] = {0, 0, 0}; // result MSB, result LSB, configuration
    if (i2cBusRead(I2cBus::Main, address, in, sizeof(in)) != ESP_OK) {
      return false;
    }
    if ((in[2] & kModeMask) != kMode) {
      return false;
    }
    if ((in[2] & kStart) == 0) {
      const int16_t raw = static_cast<int16_t>((in[0] << 8) | in[1]);
      *millivolts       = static_cast<float>(raw) * kLsbMillivolts;
      *saturated        = raw >= kFullScale;
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
  return false;
}
