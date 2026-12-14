#include "drivers/stc8.h"

#include <cstdint>

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "config/display_config.h"
#include "system/i2c_bus.h"

namespace {

const char *TAG = "STC8";

// The microcontroller may not acknowledge for a while after power-up or a
// soft reset of the ESP32: 5 attempts, as in the current firmware
// (Firmware/Display_HMI/src/tasks/UITask.cpp, UI_Task). With the 100 ms of
// settling before the first one and 150 ms between attempts this waits up to
// about 740 ms, the figure of the risk table of the plan (cold start).
constexpr int kAttempts               = 5;
constexpr TickType_t kSettle          = pdMS_TO_TICKS(100);
constexpr TickType_t kRetrySpacing    = pdMS_TO_TICKS(150);
constexpr TickType_t kAfterBuzzerOff  = pdMS_TO_TICKS(20);
constexpr TickType_t kBacklightLockMs = pdMS_TO_TICKS(1000);

// The buzzer is driven from the link task every 10 ms, so it never sleeps
// between attempts: a failed write is tried again on a later call, no sooner
// than this, and a run of kAttempts failures counts as one failure.
constexpr int64_t kBuzzerRetryUs = 50 * 1000;

StaticSemaphore_t s_lock_buf;
SemaphoreHandle_t s_lock = nullptr;

bool s_init_done = false;
bool s_init_ok   = false;

// Last level written to the buzzer, and whether it is known: after a failed
// write the level of the microcontroller is not known and the next call
// writes again whatever it asks for.
bool s_buzzer_known       = false;
bool s_buzzer_level       = false;
int s_buzzer_fail_run     = 0;
int64_t s_buzzer_retry_us = 0; // no attempt before this time (after a failure)

volatile unsigned s_failures = 0;

bool command(uint8_t value)
{
  return i2cBusWrite(I2C_ADDR_BACKLIGHT, &value, 1) == ESP_OK;
}

// One command with every retry, sleeping between attempts. Only for the
// callers that may wait (start-up and backlight), never for the buzzer.
bool commandRetried(uint8_t value)
{
  for (int attempt = 0; attempt < kAttempts; attempt++) {
    if (command(value)) {
      return true;
    }
    if (attempt + 1 < kAttempts) {
      vTaskDelay(kRetrySpacing);
    }
  }
  s_failures = s_failures + 1;
  ESP_LOGE(TAG, "board microcontroller (0x%02X) does not take command %u",
           static_cast<unsigned>(I2C_ADDR_BACKLIGHT), static_cast<unsigned>(value));
  return false;
}

} // namespace

bool stc8Init(void)
{
  // Called once from app_main before the user interface starts. A second call
  // only returns the first result: nothing is created twice.
  if (s_init_done) {
    return s_init_ok;
  }
  // Static: no heap block is taken before the bounce buffers of the panel.
  s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);

  xSemaphoreTake(s_lock, portMAX_DELAY);
  vTaskDelay(kSettle);
  // The buzzer silent first: after a soft reset the microcontroller keeps the
  // level it had, and a buzzer left sounding is not a signal of this display
  // (risk table of the plan, cold start).
  const bool buzzer_ok = commandRetried(I2C_CMD_BUZZER_OFF);
  s_buzzer_known       = buzzer_ok;
  s_buzzer_level       = false;
  vTaskDelay(kAfterBuzzerOff);
  const bool bl_ok = commandRetried(DISPLAY_BL_ON_VALUE);
  xSemaphoreGive(s_lock);

  s_init_ok   = bl_ok;
  s_init_done = true;
  ESP_LOGI(TAG, "buzzer off %s, backlight %s", buzzer_ok ? "ok" : "FAILED",
           bl_ok ? "on" : "FAILED (panel stays dark)");
  return bl_ok;
}

bool stc8Backlight(bool on)
{
  if (s_lock == nullptr || xSemaphoreTake(s_lock, kBacklightLockMs) != pdTRUE) {
    return false;
  }
  const bool ok = commandRetried(on ? DISPLAY_BL_ON_VALUE : DISPLAY_BL_OFF_VALUE);
  xSemaphoreGive(s_lock);
  return ok;
}

bool stc8Buzzer(bool on)
{
  if (s_lock == nullptr) {
    return false;
  }
  // Never waits for the lock: the backlight may hold it while it sleeps
  // between retries, and the link task must keep reading the UART. The level
  // stays pending and the next call (10 ms later) tries again.
  if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
    return false;
  }
  bool ok = true;
  if (!s_buzzer_known || s_buzzer_level != on) {
    const int64_t now_us = esp_timer_get_time();
    if (now_us < s_buzzer_retry_us) {
      ok = false; // spacing between attempts, without sleeping
    } else if (command(on ? I2C_CMD_BUZZER_ON : I2C_CMD_BUZZER_OFF)) {
      s_buzzer_known    = true;
      s_buzzer_level    = on;
      s_buzzer_fail_run = 0;
    } else {
      ok                = false;
      s_buzzer_known    = false;
      s_buzzer_retry_us = now_us + kBuzzerRetryUs;
      if (++s_buzzer_fail_run >= kAttempts) {
        // Counted, and tried again: a buzzer that cannot be silenced or
        // sounded must keep being commanded, never given up on.
        s_buzzer_fail_run = 0;
        s_failures        = s_failures + 1;
        ESP_LOGE(TAG, "buzzer %s: board microcontroller does not answer", on ? "on" : "off");
      }
    }
  }
  xSemaphoreGive(s_lock);
  return ok;
}

unsigned stc8Failures(void)
{
  return s_failures;
}
