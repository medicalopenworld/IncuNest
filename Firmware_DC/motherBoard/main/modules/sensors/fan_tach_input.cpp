#include "modules/sensors/fan_tach_input.h"

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "hal/gpio_ll.h"

#include "config/board.h"
#include "fan_speed.h"
#include "modules/control/fan_tach.h"

namespace {

constexpr uint32_t kSettleUs = 10; // FAN_TACH_SETTLE_US
// 10000 rpm at most: ~375 periods a second, 4 between two cycles of the
// control task (10 ms). Room for a control task held up for 400 ms.
constexpr UBaseType_t kQueueLen = 160;

QueueHandle_t s_periods = nullptr;
FanTach s_tach;
volatile uint32_t s_glitches = 0;

// The interrupt is registered as IRAM-safe, so it also runs while the flash
// cache is off (any write to NVS or to the filesystem), and then nothing it
// calls may live in flash. `flatten` forces fan_tach_edge() into this function:
// it is `static inline`, but a debug build (-Og) leaves it out of line, in
// flash, and the first edge of the tachometer during a flash write was a
// CacheError panic (seen on the bench on 2026-12-13, the first day with a
// tachometer). tools/check_isr_iram.py checks the result after every build.
__attribute__((flatten)) void IRAM_ATTR fanTachIsr(void *)
{
  const uint32_t now = static_cast<uint32_t>(esp_timer_get_time());
  esp_rom_delay_us(kSettleUs);
  const bool level = gpio_ll_get_level(&GPIO, FAN_SPEED_FEEDBACK) != 0;
  const uint32_t period = fan_tach_edge(&s_tach, level, now, kFanMinPeriodUs);
  s_glitches = s_tach.glitches;
  if (period != 0) {
    BaseType_t woken = pdFALSE;
    xQueueSendFromISR(s_periods, &period, &woken); // full queue: the period is lost
    portYIELD_FROM_ISR(woken);
  }
}

} // namespace

bool fanTachStart(void)
{
  fan_tach_init(&s_tach);
  s_periods = xQueueCreate(kQueueLen, sizeof(uint32_t));
  if (s_periods == nullptr) {
    return false;
  }
  esp_err_t err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) { // already installed is fine
    return false;
  }
  return gpio_set_intr_type(FAN_SPEED_FEEDBACK, GPIO_INTR_ANYEDGE) == ESP_OK &&
         gpio_isr_handler_add(FAN_SPEED_FEEDBACK, fanTachIsr, nullptr) == ESP_OK &&
         gpio_intr_enable(FAN_SPEED_FEEDBACK) == ESP_OK;
}

uint32_t fanTachNextPeriod(void)
{
  uint32_t period = 0;
  if (s_periods == nullptr || xQueueReceive(s_periods, &period, 0) != pdTRUE) {
    return 0;
  }
  return period;
}

uint32_t fanTachGlitches(void)
{
  return s_glitches;
}
