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
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_timer.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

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
#include "system/crash_reporter.h"
#include "system/board_sensors.h"
#include "system/i2c_bus.h"
#include "system/initHardware.h"
#include "system/modem_manager.h"
#include "system/power_rails.h"
#include "system/remote_restart.h"
#include "system/stored_settings.h"
#include "system/system_clock.h"
#include "system/tb_client.h"
#include "system/wifi_manager.h"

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

// The restarts the bench can cause on purpose ("crash=..." below), to check
// what survives them (the kept clock, PRB-80) and that the watchdogs restart.
// Run 200 ms later from an esp_timer, so that the HTTP answer goes out first.
void benchCrashAbort(void *)
{
  ESP_LOGW(TAG, "bench: abort()");
  abort();
}

void benchCrashIntWdt(void *)
{
  ESP_LOGW(TAG, "bench: interrupts off and spinning: the interrupt watchdog");
  portDISABLE_INTERRUPTS();
  for (;;) {
  }
}

bool benchCrashLater(esp_timer_cb_t cb)
{
  static esp_timer_handle_t timer = nullptr;
  if (timer != nullptr) {
    return false; // one is already on its way
  }
  const esp_timer_create_args_t args = {cb, nullptr, ESP_TIMER_TASK, "bench_crash", false};
  return esp_timer_create(&args, &timer) == ESP_OK && esp_timer_start_once(timer, 200000) == ESP_OK;
}

// "crash=<kind> 1234": abort (a panic), task_wdt or comm_wdt (the control or
// the communication task stops feeding the task watchdog) or int_wdt. The code is there so that no stray
// line restarts the board. All refused while an output may be energised (the
// actuators enabled or the humidifier on): the outputs keep their state while
// the panic handler writes the core dump, until the restart.
bool benchCrash(const char *arg)
{
  char kind[12] = {};
  int code      = 0;
  if (sscanf(arg, "%11s %d", kind, &code) != 2 || code != 1234) {
    return false;
  }
  const ActuatorsStatus act = actuatorsStatus();
  if (act.enable || act.humidifier_written) {
    ESP_LOGW(TAG, "bench: crash refused, an output may be energised (enable %d, humidifier %d)",
             act.enable ? 1 : 0, act.humidifier_written ? 1 : 0);
    return false;
  }
  if (strcmp(kind, "abort") == 0) {
    return benchCrashLater(benchCrashAbort);
  }
  if (strcmp(kind, "task_wdt") == 0) {
    return actuatorsBenchStall();
  }
  if (strcmp(kind, "int_wdt") == 0) {
    return benchCrashLater(benchCrashIntWdt);
  }
  if (strcmp(kind, "comm_wdt") == 0) {
    return CommunicationHost_BenchStall();
  }
  return false;
}

// "serial=<n> 1234": writes the serial number of a unit that has none (0 or
// not written), as the flasher of the factory does, so that a bench board can
// register in ThingsBoard. Never overwrites a serial already set. Read at the
// next start-up: restart the board after it (/restart).
bool benchSerial(const char *arg)
{
  long serial = 0;
  int code    = 0;
  if (sscanf(arg, "%ld %d", &serial, &code) != 2 || code != 1234 || serial <= 0 ||
      serial > 99999) {
    return false;
  }
  nvs_handle_t h;
  if (nvs_open("mb_cfg", NVS_READWRITE, &h) != ESP_OK) {
    return false;
  }
  int32_t current = 0;
  const esp_err_t got = nvs_get_i32(h, "serial", &current);
  bool ok             = false;
  if (got == ESP_ERR_NVS_NOT_FOUND || (got == ESP_OK && current == 0)) {
    ok = nvs_set_i32(h, "serial", static_cast<int32_t>(serial)) == ESP_OK && nvs_commit(h) == ESP_OK;
  }
  nvs_close(h);
  ESP_LOGW(TAG, "bench: serial %ld %s (stored %" PRId32 ")", serial, ok ? "written" : "refused",
           current);
  return ok;
}

// POST /debug/act: the bench orders of the actuators, and three that are not of
// an actuator: "baby_wipe=1234" wipes every baby profile, history and weight
// curve (to leave the bench clean after a test), and "crash=<kind> 1234"
// restarts the board on purpose (benchCrash()); "serial=<n> 1234" sets the
// serial number of a unit that has none (benchSerial()); "remote_restart=1234"
// starts the remote restart of the RPC, with the same checks, without the
// server; "wifi_off=<s>" leaves the WiFi for that long, to try the 2G.
bool benchActLine(const char *line)
{
  static const char kWipe[]  = "baby_wipe=";
  static const char kCrash[] = "crash=";
  if (strncmp(line, kWipe, sizeof(kWipe) - 1) == 0) {
    return babyModuleRequestWipe(atoi(line + sizeof(kWipe) - 1));
  }
  if (strncmp(line, kCrash, sizeof(kCrash) - 1) == 0) {
    return benchCrash(line + sizeof(kCrash) - 1);
  }
  static const char kSerial[] = "serial=";
  if (strncmp(line, kSerial, sizeof(kSerial) - 1) == 0) {
    return benchSerial(line + sizeof(kSerial) - 1);
  }
  static const char kWifiOff[] = "wifi_off=";
  if (strncmp(line, kWifiOff, sizeof(kWifiOff) - 1) == 0) {
    return wifiManagerBenchPause(strtoul(line + sizeof(kWifiOff) - 1, nullptr, 10));
  }
  if (strcmp(line, "remote_restart=1234") == 0) {
    return remoteRestartRequest("bench") == REMOTE_RESTART_OK;
  }
  return actuatorsBenchCommand(line);
}

// The network is the product's own (system/wifi_manager): the bench only
// serves HTTP on it.
constexpr incunest_dc_bench_config_t kBench = {
    nullptr,        // hostname_prefix: the network task names the station
    nullptr,        // wifi_nvs_namespace: the network task owns the WiFi
    boardStateJson, // state_extra
    CommunicationHost_InjectLine, // inject_line: a line "of the display"
    alarmsBenchCommand,           // sim_line: made-up measurements and forced alarms
    benchActLine,                 // act_line: bench orders for the actuators (and baby_wipe)
    nullptr,                      // screen_grab: the board has no screen
    false,                        // mem_counters_only: no panel to disturb
};

} // namespace

extern "C" void app_main(void)
{
  // First of all: the push button only powers the board while it is pressed.
  powerLatch();
  const uint32_t latched_ms = esp_log_timestamp(); // counted from the bootloader
  crashReporterInit(); // before the bench copy of the log, which chains to it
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
  // stamp with it from their start (finding PRB-80).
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

  // The WiFi of the product (E1.3), then the bench HTTP server on it.
  wifiManagerStart(settings.serialNumber);
  // ThingsBoard over that WiFi; does nothing unless CONFIG_INCUNEST_DC_TB is set.
  tbClientStart(settings.serialNumber);
  // The 2G link; does nothing unless CONFIG_INCUNEST_DC_MODEM.
  modemManagerStart();
  // Development aid; does nothing unless CONFIG_INCUNEST_DC_BENCH_NET is set.
  incunest_dc_bench_start(&kBench);

  for (;;) {
    vTaskDelay(kMemReportPeriod);
    incunest_dc_mem_log("idle");
  }
}
