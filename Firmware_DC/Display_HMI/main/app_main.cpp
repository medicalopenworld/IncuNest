/*
 * IncuNest-DC Display_HMI — entry point.
 *
 * Start order, and why:
 *   1. I2C bus, then the board microcontroller (stc8Init): buzzer silent and
 *      backlight on before any screen needs them. Called here and not from
 *      the user-interface task because the link task drives the same
 *      microcontroller (buzzer) and must find it ready whatever the state of
 *      the screens. stc8Init takes no heap block (static mutex). Then the
 *      settings kept in NVS (stage D6): the screens are built in the stored
 *      language. The task that writes them starts after the panel.
 *   2. The user interface: the panel takes its bounce buffers first, two
 *      large contiguous blocks of internal RAM that WiFi would fragment.
 *   3. The link with the motherBoard, once the panel is up (its task starts
 *      sending HMI,REQ,STATE at once, and the heartbeat carries the loop
 *      counter of the user interface).
 *   4. The bench network, last.
 */
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_chip_info.h"
#include "esp_flash.h"
#include "esp_idf_version.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "config/display_config.h"
#include "debug/hmi_state.h"
#include "debug/screen_grab.h"
#include "ui/trend_dialog.h"
#include "system/trend_persist.h"
#include "drivers/lcd_panel.h"
#include "drivers/stc8.h"
#include "incunest_dc_bench.h"
#include "incunest_dc_mem.h"
#include "protocol/CommTask.h"
#include "system/i2c_bus.h"
#include "system/settings_store.h"
#include "tasks/UITask.h"

namespace {

const char *TAG = "HMI";

constexpr TickType_t kMemReportPeriod = pdMS_TO_TICKS(10000);
constexpr TickType_t kPanelWait       = pdMS_TO_TICKS(5000);

// POST /debug/act on the display: "touch <x> <y> [ms]" (default 150 ms),
// "drag <x0> <y0> <x1> <y1> <ms>" and
// "freeze <ms>", so that the bench can drive the screens without a finger;
// "vitsim <s>" and "svcsim <id> <hours> <threshold>" make up what the board
// would say (pulse oximeter, service hours of one actuator); "trendsim
// <hours>" fills the 24 h trend with made-up curves; "lcdrestart <count>
// <period ms>" restarts the transfer to the panel that many times,
// "lcdsync on|off" switches the net of the panel, "lcdshift <us> <frames>"
// shifts the picture on purpose, "lcdhard" starts the transfer from scratch
// (drivers/lcd_panel.h), "lcdhog <copies>" copies the whole frame buffer
// in a row (debug/screen_grab.h), "lcdmarks on|off" shows a mark in each
// corner of the panel and "fswrite <kB> <gap ms>" writes a file of that size
// to the filesystem in blocks of 4 kB (tasks/UITask.h).
bool hmiBenchAct(const char *line)
{
  unsigned x = 0, y = 0, ms = 150;
  if (sscanf(line, "touch %u %u %u", &x, &y, &ms) >= 2) {
    if (x >= DISPLAY_WIDTH || y >= DISPLAY_HEIGHT || ms == 0 || ms > 10000) {
      return false;
    }
    UI_BenchTouch(static_cast<uint16_t>(x), static_cast<uint16_t>(y), ms);
    return true;
  }
  unsigned x1 = 0, y1 = 0;
  if (sscanf(line, "drag %u %u %u %u %u", &x, &y, &x1, &y1, &ms) == 5) {
    if (x >= DISPLAY_WIDTH || y >= DISPLAY_HEIGHT || x1 >= DISPLAY_WIDTH || y1 >= DISPLAY_HEIGHT ||
        ms < 50 || ms > 10000) {
      return false;
    }
    UI_BenchDrag(static_cast<uint16_t>(x), static_cast<uint16_t>(y), static_cast<uint16_t>(x1),
                 static_cast<uint16_t>(y1), ms);
    return true;
  }
  if (sscanf(line, "freeze %u", &ms) == 1 && ms > 0 && ms <= 60000) {
    UI_BenchFreeze(ms);
    return true;
  }
  unsigned seconds = 0;
  if (sscanf(line, "vitsim %u", &seconds) == 1 && seconds > 0 && seconds <= 3600) {
    Communication_BenchVitals(seconds);
    return true;
  }
  unsigned id = 0, hours = 0, threshold = 0;
  if (sscanf(line, "svcsim %u %u %u", &id, &hours, &threshold) == 3) {
    return Communication_BenchService(id, hours, threshold);
  }
  unsigned count = 0, period = 0;
  if (sscanf(line, "lcdrestart %u %u", &count, &period) == 2) {
    if (count > 10000 || period < 20 || period > 60000) {
      return false;
    }
    lcdPanelBenchRestarts(count, period);
    return true;
  }
  unsigned copies = 0;
  if (sscanf(line, "lcdhog %u", &copies) == 1) {
    return copies >= 1 && copies <= 20 && hmiScreenBenchHog(copies);
  }
  if (strncmp(line, "lcdhard", 7) == 0) {
    lcdPanelBenchHard();
    return true;
  }
  unsigned late = 0, frames = 0;
  if (sscanf(line, "lcdshift %u %u", &late, &frames) == 2) {
    if (late > 20000 || frames == 0 || frames > 500) {
      return false;
    }
    lcdPanelBenchShift(late, frames);
    return true;
  }
  if (strncmp(line, "lcdsync on", 10) == 0 || strncmp(line, "lcdsync off", 11) == 0) {
    lcdPanelBenchNet(line[9] == 'n');
    return true;
  }
  if (strncmp(line, "lcdmarks on", 11) == 0 || strncmp(line, "lcdmarks off", 12) == 0) {
    UI_BenchMarks(line[10] == 'n');
    return true;
  }
  unsigned kb = 0, gap = 0;
  if (sscanf(line, "fswrite %u %u", &kb, &gap) == 2) {
    if (kb == 0 || kb > 512 || gap > 10000) {
      return false;
    }
    UI_BenchFsWrite(kb, gap);
    return true;
  }
  if (sscanf(line, "trendsim %u", &hours) == 1) {
    return TrendDialog_BenchFill(hours);
  }
  // A dump of the trend at the next pass, without waiting for the 30 min (an
  // append to the journal when possible; "full" forces a snapshot). Refused
  // while the I/O is not allowed (alarm, link down) or nothing can be dumped.
  if (strcmp(line, "trenddump") == 0 || strcmp(line, "trenddump full") == 0) {
    return TrendPersist_BenchDump(line[9] != '\0');
  }
  return false;
}

// Bench network (development aid): the WiFi network the current firmware of
// the display stored in NVS is reused, read only.
const incunest_dc_bench_config_t kBench = {
    "incunest-dc-hmi", // hostname_prefix
    "hmi_wifi",        // wifi_nvs_namespace
    hmiStateJson,      // state_extra
    nullptr,           // inject_line: not offered by the display
    nullptr,           // sim_line: not offered by the display
    hmiBenchAct,       // act_line: simulated touches and a hung interface
    hmiScreenGrab,     // screen_grab: GET /debug/screenshot
    true,              // mem_counters_only: no heap walk while the panel runs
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
  // Up to ~740 ms while the microcontroller wakes up; false leaves the panel
  // dark, and the user interface reports it (UiStatus::backlight_ok).
  if (!stc8Init()) {
    ESP_LOGE(TAG, "board microcontroller not answering: no backlight, no buzzer");
  }

  // The settings before the screens: they are built in the stored language.
  // NVS takes a few small blocks only; its writing task starts after the
  // panel has its buffers.
  SettingsStore_Load();

  // The panel first: its bounce buffers need two large contiguous blocks of
  // internal RAM, which WiFi would fragment.
  UI_Start();
  for (TickType_t waited = 0; !UI_IsLcdPanelReady() && waited < kPanelWait; waited += 10) {
    vTaskDelay(10);
  }
  // From here on the panel is fed by an interrupt with 0.4 ms to spare: no
  // heap walk any more (incunest_dc_mem.h).
  incunest_dc_mem_log_counters("panel");
  SettingsStore_Start();

  Communication_Start();

  // Development aid; does nothing unless CONFIG_INCUNEST_DC_BENCH_NET is set.
  incunest_dc_bench_start(&kBench);

  for (;;) {
    vTaskDelay(kMemReportPeriod);
    incunest_dc_mem_log_counters("idle");
  }
}
