#include "drivers/backlight.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "config/display_config.h"
#include "system/i2c_bus.h"

namespace {

const char *TAG = "BL";

constexpr int kAttempts            = 5;
constexpr TickType_t kRetrySpacing = pdMS_TO_TICKS(50);

bool command(uint8_t value)
{
  return i2cBusWrite(I2C_ADDR_BACKLIGHT, &value, 1) == ESP_OK;
}

} // namespace

bool backlightInit(void)
{
  // The microcontroller needs a moment after power-up, as in the current
  // firmware.
  vTaskDelay(pdMS_TO_TICKS(100));
  command(I2C_CMD_BUZZER_OFF);
  vTaskDelay(pdMS_TO_TICKS(20));
  return backlightSet(true);
}

bool backlightSet(bool on)
{
  const uint8_t value = on ? DISPLAY_BL_ON_VALUE : DISPLAY_BL_OFF_VALUE;
  for (int attempt = 0; attempt < kAttempts; attempt++) {
    if (command(value)) {
      return true;
    }
    vTaskDelay(kRetrySpacing);
  }
  ESP_LOGE(TAG, "board microcontroller (0x%02X) does not answer", I2C_ADDR_BACKLIGHT);
  return false;
}
