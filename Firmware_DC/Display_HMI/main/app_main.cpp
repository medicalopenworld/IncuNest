/*
 * IncuNest-DC Display_HMI — entry point (stage E1.1).
 *
 * Starts the panel, LVGL and the touch screen, the link with the motherBoard
 * and a provisional screen that shows the measurements the board sends. The
 * user interface of the product is ported later.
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

#include "debug/hmi_state.h"
#include "incunest_dc_bench.h"
#include "incunest_dc_mem.h"
#include "protocol/CommTask.h"
#include "system/i2c_bus.h"
#include "tasks/UITask.h"

namespace {

const char *TAG = "HMI";

constexpr TickType_t kMemReportPeriod = pdMS_TO_TICKS(10000);
constexpr TickType_t kPanelWait       = pdMS_TO_TICKS(5000);

// Bench network (development aid): the WiFi network the current firmware of
// the display stored in NVS is reused, read only.
const incunest_dc_bench_config_t kBench = {
    "incunest-dc-hmi", // hostname_prefix
    "hmi_wifi",        // wifi_nvs_namespace
    hmiStateJson,      // state_extra
    nullptr,           // inject_line: not offered by the display
    nullptr,           // sim_line: not offered by the display
    nullptr,           // act_line: not offered by the display
};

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
  incunest_dc_bench_log_start();
  log_identity();
  incunest_dc_mem_log("boot");

  const esp_err_t i2c_err = i2cBusInit();
  if (i2c_err != ESP_OK) {
    ESP_LOGE(TAG, "I2C bus not available: %s", esp_err_to_name(i2c_err));
  }

  // The panel first: its bounce buffers need two large contiguous blocks of
  // internal RAM, which WiFi would fragment.
  UI_Start();
  for (TickType_t waited = 0; !UI_IsLcdPanelReady() && waited < kPanelWait; waited += 10) {
    vTaskDelay(10);
  }
  incunest_dc_mem_log("panel");

  Communication_Start();

  // Development aid; does nothing unless CONFIG_INCUNEST_DC_BENCH_NET is set.
  incunest_dc_bench_start(&kBench);

  for (;;) {
    vTaskDelay(kMemReportPeriod);
    incunest_dc_mem_log("idle");
  }
}
