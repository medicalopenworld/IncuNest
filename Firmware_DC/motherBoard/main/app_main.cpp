/*
 * IncuNest-DC motherBoard — entry point (stage E1.1).
 *
 * Start-up of the V19 board: power latch, every actuator output in its safe
 * state, 5 V rail on, modem and AFE4490 off. Then it reports free memory
 * every 10 s. Stage E1.1 switches no actuator on: no PWM is configured.
 * With CONFIG_INCUNEST_DC_BENCH_NET it also joins the bench WiFi network.
 */
#include <cinttypes>
#include <cstdint>
#include <cstdio>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "incunest_dc_bench.h"
#include "incunest_dc_mem.h"
#include "system/i2c_bus.h"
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

// Devices that answered on the primary I2C bus at start-up.
uint8_t s_i2c_found[16];
size_t s_i2c_count = 0;

void scan_i2c()
{
  const esp_err_t err = i2cMainInit();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "primary I2C bus not available: %s", esp_err_to_name(err));
    return;
  }
  s_i2c_count = i2cMainScan(s_i2c_found, sizeof(s_i2c_found));
  char list[sizeof(s_i2c_found) * 5 + 1] = "";
  size_t used = 0;
  for (size_t i = 0; i < s_i2c_count; i++) {
    used += static_cast<size_t>(
        std::snprintf(list + used, sizeof(list) - used, " 0x%02X", s_i2c_found[i]));
  }
  ESP_LOGI(TAG, "primary I2C bus: %u devices:%s", static_cast<unsigned>(s_i2c_count), list);
}

// What the motherBoard adds to GET /debug/state of the bench network.
size_t bench_state(char *buf, size_t len)
{
  char list[sizeof(s_i2c_found) * 4 + 1] = ""; // decimal addresses, as JSON wants
  size_t used = 0;
  for (size_t i = 0; i < s_i2c_count; i++) {
    used += static_cast<size_t>(std::snprintf(list + used, sizeof(list) - used,
                                              (i == 0) ? "%u" : ",%u",
                                              static_cast<unsigned>(s_i2c_found[i])));
  }
  const int n = std::snprintf(buf, len, ",\"board\":{\"mains_ok\":%d,\"i2c\":[%s]}",
                              mainsPresentPin() ? 1 : 0, list);
  return (n > 0) ? static_cast<size_t>(n) : 0;
}

// The network is the one the current firmware stored: same NVS namespace.
constexpr incunest_dc_bench_config_t kBench = {
    "incunest-dc", // hostname_prefix
    "mb_wifi",     // wifi_nvs_namespace
    bench_state,   // state_extra
};

} // namespace

extern "C" void app_main(void)
{
  // First of all: the push button only powers the board while it is pressed.
  powerLatch();
  const uint32_t latched_ms = esp_log_timestamp(); // counted from the bootloader
  incunest_dc_bench_log_start();

  log_identity();
  ESP_LOGI(TAG, "power latched %" PRIu32 " ms after reset", latched_ms);

  // Actuators off before the 5 V rail comes up: the humidifier hangs from it.
  initGPIO();
  powerRailsInit();
  pwr5vSet(true);
  vTaskDelay(kRail5vSettle);
  gsmPowerSet(false); // the modem stays off until the 2G stage (E1.4)

  ESP_LOGI(TAG, "rails: 5V=on modem=off afe=power-down mains_ok=%d actuators=off",
           mainsPresentPin() ? 1 : 0);
  scan_i2c();
  incunest_dc_mem_log("boot");

  // Development aid; does nothing unless CONFIG_INCUNEST_DC_BENCH_NET is set.
  incunest_dc_bench_start(&kBench);

  for (;;) {
    vTaskDelay(kMemReportPeriod);
    incunest_dc_mem_log("idle");
  }
}
