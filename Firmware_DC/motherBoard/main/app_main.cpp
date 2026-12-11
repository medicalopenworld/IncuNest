/*
 * IncuNest-DC motherBoard — entry point (stage E1.1, skeleton).
 *
 * This skeleton only identifies itself and reports free memory. It configures
 * no GPIO and drives no actuator. Board start-up (power latch, safe actuator
 * states, 5 V rail) arrives with the V19 hardware layer, the next step of
 * E1.1; until then it is not meant to run on a board with actuators connected.
 */
#include <cinttypes>
#include <cstdint>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "incunest_dc_mem.h"

namespace {

const char *TAG = "MB";

constexpr TickType_t kMemReportPeriod = pdMS_TO_TICKS(10000);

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
  log_identity();
  incunest_dc_mem_log("boot");

  for (;;) {
    vTaskDelay(kMemReportPeriod);
    incunest_dc_mem_log("idle");
  }
}
