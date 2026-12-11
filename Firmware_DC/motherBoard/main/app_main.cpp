/*
 * IncuNest-DC motherBoard — entry point (stage E1.1).
 *
 * Start-up of the V19 board: power latch, every actuator output in its safe
 * state, 5 V rail on, modem and AFE4490 off. Then it reports free memory
 * every 10 s. Stage E1.1 switches no actuator on: no PWM is configured.
 */
#include <cinttypes>
#include <cstdint>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "incunest_dc_mem.h"
#include "system/initHardware.h"
#include "system/power_rails.h"

namespace {

const char *TAG = "MB";

constexpr TickType_t kMemReportPeriod = pdMS_TO_TICKS(10000);

// Soft start of the 5 V buck (1.5 ms) plus the 3v3_ANA regulator behind it.
constexpr TickType_t kRail5vSettle = pdMS_TO_TICKS(10);

void log_identity()
{
  const esp_app_desc_t *app = esp_app_get_description();
  esp_chip_info_t chip;
  esp_chip_info(&chip);
  uint32_t flash_bytes = 0;
  esp_flash_get_size(nullptr, &flash_bytes);

  ESP_LOGI(TAG, "%s %s (built %s %s), ESP-IDF %s", app->project_name, app->version,
           app->date, app->time, esp_get_idf_version());
  ESP_LOGI(TAG, "chip rev %u.%u, %u cores, flash %" PRIu32 " MB, reset reason %d",
           static_cast<unsigned>(chip.revision / 100), static_cast<unsigned>(chip.revision % 100),
           static_cast<unsigned>(chip.cores), flash_bytes / (1024u * 1024u),
           static_cast<int>(esp_reset_reason()));
}

} // namespace

extern "C" void app_main(void)
{
  // First of all: the push button only powers the board while it is pressed.
  powerLatch();
  const int64_t latched_us = esp_timer_get_time();

  log_identity();
  ESP_LOGI(TAG, "power latched %" PRId64 " ms after start-up", latched_us / 1000);

  // Actuators off before the 5 V rail comes up: the humidifier hangs from it.
  initGPIO();
  powerRailsInit();
  pwr5vSet(true);
  vTaskDelay(kRail5vSettle);
  gsmPowerSet(false); // the modem stays off until the 2G stage (E1.4)

  ESP_LOGI(TAG, "rails: 5V=on modem=off afe=power-down mains_ok=%d actuators=off",
           mainsPresentPin() ? 1 : 0);
  incunest_dc_mem_log("boot");

  for (;;) {
    vTaskDelay(kMemReportPeriod);
    incunest_dc_mem_log("idle");
  }
}
