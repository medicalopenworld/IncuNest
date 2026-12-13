/*
 * IncuNest-DC motherBoard — entry point.
 *
 * Start-up of the V19 board: power latch, every actuator output in its safe
 * state, 5 V rail on, modem and AFE4490 off; then the tasks of the sensors,
 * the link with the display, the actuators and the alarms. It reports free
 * memory every 10 s.
 * With CONFIG_INCUNEST_DC_BENCH_NET it also joins the bench WiFi network.
 */
#include <cinttypes>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "config/board.h"
#include "debug/board_state.h"
#include "incunest_dc_bench.h"
#include "incunest_dc_mem.h"
#include "modules/actuators/actuators_module.h"
#include "modules/alarms/alarms_module.h"
#include "modules/baby/baby_module.h"
#include "modules/spo2/spo2_module.h"
#include "modules/sensors/sensors_module.h"
#include "protocol/CommTask.h"
#include "system/board_sensors.h"
#include "system/i2c_bus.h"
#include "system/initHardware.h"
#include "system/power_rails.h"
#include "system/stored_settings.h"
#include "system/system_clock.h"

namespace {

const char *TAG = "MB";

constexpr TickType_t kMemReportPeriod = pdMS_TO_TICKS(10000);

// The 5 V buck feeds the 3v3_ANA regulator, and that one the ADS1110 of the
// skin probe: the rail is taken as up when the ADS1110 answers.
constexpr TickType_t kAnalogRailPoll    = pdMS_TO_TICKS(5);
constexpr TickType_t kAnalogRailTimeout = pdMS_TO_TICKS(500);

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

// Waits for the analogue supply after the 5 V rail has been enabled. Returns
// the time it took in ms, or -1 if the ADS1110 did not answer in time.
int wait_analog_rail()
{
  const TickType_t start = xTaskGetTickCount();
  for (;;) {
    const TickType_t waited = xTaskGetTickCount() - start;
    if (i2cBusProbe(I2cBus::Main, ADS1110_I2C_ADDRESS)) {
      return static_cast<int>(pdTICKS_TO_MS(waited));
    }
    if (waited >= kAnalogRailTimeout) {
      return -1;
    }
    vTaskDelay(kAnalogRailPoll);
  }
}

// POST /debug/act: the bench orders of the actuators, and one that is not of
// an actuator: "baby_wipe=1234" wipes every baby profile, history and weight
// curve (to leave the bench clean after a test).
bool benchActLine(const char *line)
{
  static const char kWipe[] = "baby_wipe=";
  if (strncmp(line, kWipe, sizeof(kWipe) - 1) == 0) {
    return babyModuleRequestWipe(atoi(line + sizeof(kWipe) - 1));
  }
  return actuatorsBenchCommand(line);
}

// The network is the one the current firmware stored: same NVS namespace.
constexpr incunest_dc_bench_config_t kBench = {
    "incunest-dc",  // hostname_prefix
    "mb_wifi",      // wifi_nvs_namespace
    boardStateJson, // state_extra
    CommunicationHost_InjectLine, // inject_line: a line "of the display"
    alarmsBenchCommand,           // sim_line: made-up measurements and forced alarms
    benchActLine,                 // act_line: bench orders for the actuators (and baby_wipe)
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
  const esp_err_t i2c_err = i2cBusInit(I2cBus::Main);
  if (i2c_err != ESP_OK) {
    ESP_LOGE(TAG, "primary I2C bus not available: %s", esp_err_to_name(i2c_err));
  }
  pwr5vSet(true);
  const int analog_ms = wait_analog_rail();
  gsmPowerSet(false); // the modem stays off until the 2G stage (E1.4)

  ESP_LOGI(TAG, "rails: 5V=on modem=off afe=power-down mains_ok=%d actuators=off",
           mainsPresentPin() ? 1 : 0);
  if (analog_ms >= 0) {
    ESP_LOGI(TAG, "3v3_ANA up %d ms after enabling the 5 V rail", analog_ms);
  } else {
    ESP_LOGE(TAG, "3v3_ANA not up %d ms after enabling the 5 V rail: no ADS1110",
             static_cast<int>(pdTICKS_TO_MS(kAnalogRailTimeout)));
  }
  if (boardSensorsInit()) {
    ESP_LOGI(TAG, "supply monitors ready");
  }
  // Before anything reads the clock: the baby profiles and the alarm log
  // stamp with it from their start (finding H-80).
  systemClockKeepRestore();
  const DeviceSettings &settings = storedSettingsLoad();
  sensorsStart(settings);
  CommunicationHost_Init(settings);
  actuatorsStart(settings, storedSettingsReport().restoreState);
  alarmsStart(settings, storedSettingsReport().restoreState);
  // The pulse oximeter last: its interrupt joins the GPIO interrupt service
  // the tachometer installed, and nothing above waits for it.
  spo2Start();
  incunest_dc_mem_log("boot");

  // Development aid; does nothing unless CONFIG_INCUNEST_DC_BENCH_NET is set.
  incunest_dc_bench_start(&kBench);

  for (;;) {
    vTaskDelay(kMemReportPeriod);
    incunest_dc_mem_log("idle");
  }
}
