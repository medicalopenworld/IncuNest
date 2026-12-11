#include "drivers/ads1110.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "system/i2c_bus.h"

namespace {

// [ST/DRDY=1][SC=1 single-shot][00][DR=01: 60 SPS, 14 bits][PGA=00: gain 1]
constexpr uint8_t kStartSingleShot = 0xC4;
constexpr uint8_t kNotReady        = 0x80; // ST/DRDY reads 1 until the result is new
constexpr int16_t kFullScale       = 8191;
constexpr float kLsbMillivolts     = 0.25f; // 4096 mV over 16384 counts
constexpr int kPollMs              = 10;
constexpr int kTimeoutMs           = 100;

} // namespace

bool ads1110ReadSingleShot(uint8_t address, float *millivolts, bool *saturated)
{
  if (i2cMainWrite(address, &kStartSingleShot, 1) != ESP_OK) {
    return false;
  }
  for (int waited = 0; waited <= kTimeoutMs; waited += kPollMs) {
    uint8_t in[3] = {0, 0, 0}; // result MSB, result LSB, configuration
    if (i2cMainRead(address, in, sizeof(in)) != ESP_OK) {
      return false;
    }
    if ((in[2] & kNotReady) == 0) {
      const int16_t raw = static_cast<int16_t>((in[0] << 8) | in[1]);
      *millivolts       = static_cast<float>(raw) * kLsbMillivolts;
      *saturated        = raw >= kFullScale;
      return true;
    }
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
  return false;
}
