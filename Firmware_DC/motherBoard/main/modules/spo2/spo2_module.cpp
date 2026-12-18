/*
 * IncuNest-DC motherBoard, pulse oximetry. See spo2_module.h.
 */
#include "modules/spo2/spo2_module.h"
#include "system/ppg_snapshot.h"

#include <cmath>
#include <cstdio>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "incunest_afe4490.h"

#include "config/board.h"
#include "modules/control/afe_watchdog.h"
#include "system/board_gpio.h"

namespace {

const char *TAG = "SPO2";

// One read of the library every 20 ms: 50 a second, the rate of the waveform
// on the display. The library produces 500 samples a second into a queue of
// 10 that drops the oldest, so each read takes one sample of every ten, about
// 20 ms old. Nothing here needs the other nine: the display quantities and
// the state of the probe are computed by the library on every sample, and the
// band-pass of the waveform (20 Hz, below) is the anti-aliasing filter.
constexpr uint32_t kPeriodMs    = 20;
constexpr uint32_t kStackBytes  = 4096;
constexpr UBaseType_t kPriority = 8; // above the control (6): a copy every 20 ms, nothing else
constexpr TickType_t kPdnHalfPulse = pdMS_TO_TICKS(100);

INCUNEST_AFE4490 s_afe;

// The latest sample. The task below writes it; the communication task and the
// bench read it from other tasks and the other core, so it is only touched
// inside this lock and only handed out whole. A spinlock: the section is a
// copy of about 100 bytes.
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
AFE4490Data s_latest       = {};
uint32_t s_seq             = 0;
bool s_has_sample          = false; // false: s_latest is not a measurement
Spo2LinkCounters s_link    = {};
uint32_t s_rate            = 0;     // samples read in the last whole second
uint32_t s_stack_free      = 0;
bool s_started             = false;

// Stall and stale-data detector (pure logic, copied from the current
// firmware). Only the task touches it once it runs. It does NOT restart the
// library: see afe_watchdog.h.
AfeWatchdog s_wd;

Spo2Reading toReading(const AFE4490Data &d)
{
  Spo2Reading r = {};
  r.probe     = static_cast<uint8_t>(d.probe_state);
  r.ppg_disp  = d.ppg_disp;
  r.hr_disp   = d.hr_disp;
  r.spo2_disp = d.spo2_disp;
  r.pi_disp   = d.pi_disp;
  return r;
}

void publish(const AFE4490Data &d)
{
  portENTER_CRITICAL(&s_mux);
  s_latest     = d;
  s_has_sample = true;
  s_seq++;
  portEXIT_CRITICAL(&s_mux);
}

// The AFE stopped delivering: what was published is no longer current.
void publishNoReading(void)
{
  portENTER_CRITICAL(&s_mux);
  s_has_sample = false;
  s_seq++;
  portEXIT_CRITICAL(&s_mux);
}

void spo2Task(void *)
{
  AFE4490Data data;
  bool no_reading_published = true; // nothing has been published yet
  TickType_t last_wake      = xTaskGetTickCount();
  uint32_t second_start     = esp_log_timestamp();
  uint32_t reads            = 0;

  for (;;) {
    const uint32_t now = esp_log_timestamp();
    // A sample older than AFE_WD_DATA_STALE_MS is not current. If the AFE
    // stalls the library delivers nothing, so the last sample (probe applied,
    // the last pulse rate and SpO2) would stay published and travel as live.
    if (!afe_wd_data_fresh(&s_wd, now) && !no_reading_published) {
      publishNoReading();
      no_reading_published = true;
    }
    // One event for each stall.
    if (afe_wd_stall_detected(&s_wd, now)) {
      ESP_LOGE(TAG, "no samples of the AFE for more than %u ms (stall #%lu): no reading",
               static_cast<unsigned>(AFE_WD_STALL_MS), static_cast<unsigned long>(afe_wd_stalls(&s_wd)));
    }
    if (s_afe.getData(data)) {
      afe_wd_sample(&s_wd, esp_log_timestamp());
      publish(data);
      ppgSnapshotFeed(data.ppg_disp, now);
      no_reading_published = false;
      reads++;
    }
    if (static_cast<uint32_t>(now - second_start) >= 1000) {
      const uint32_t stack = uxTaskGetStackHighWaterMark(nullptr);
      portENTER_CRITICAL(&s_mux);
      s_rate       = reads;
      s_stack_free = stack;
      portEXIT_CRITICAL(&s_mux);
      reads        = 0;
      second_start = now;
    }
    // A fixed period, not a delay after the work: one line of waveform goes
    // out for each sample read here, and a period that stretched now and then
    // would slow the sweep of the display. After a late turn, start again
    // from now instead of catching up with a burst of reads, which would hand
    // out samples 2 ms apart as if they were 20 ms apart.
    const TickType_t period = pdMS_TO_TICKS(kPeriodMs);
    vTaskDelayUntil(&last_wake, period);
    if (static_cast<TickType_t>(xTaskGetTickCount() - last_wake) > period) {
      last_wake = xTaskGetTickCount();
    }
  }
}

// "12.3" or "null": JSON has no NaN.
int putValue(char *buf, size_t len, float v, int decimals)
{
  if (!std::isfinite(v)) {
    return snprintf(buf, len, "null");
  }
  return snprintf(buf, len, "%.*f", decimals, static_cast<double>(v));
}

} // namespace

bool spo2Start(void)
{
  // Hardware reset of the AFE by PDN (active low), held low since initGPIO().
  boardGpioOutput(AFE44XX_PWDN_PIN, false);
  vTaskDelay(kPdnHalfPulse);
  gpio_set_level(AFE44XX_PWDN_PIN, 1);
  vTaskDelay(kPdnHalfPulse);

  // The bus belongs to the application; the library only adds its device
  // (chip-select by GPIO) and runs its 4-byte transactions. No DMA: nothing
  // longer than 4 bytes ever travels.
  spi_bus_config_t bus = {};
  bus.mosi_io_num      = AFE_MOSI;
  bus.miso_io_num      = AFE_MISO;
  bus.sclk_io_num      = AFE_SCK;
  bus.quadwp_io_num    = -1;
  bus.quadhd_io_num    = -1;
  bus.data4_io_num     = -1;
  bus.data5_io_num     = -1;
  bus.data6_io_num     = -1;
  bus.data7_io_num     = -1;
  esp_err_t err        = spi_bus_initialize(INCUNEST_AFE4490_HAL_SPI_HOST, &bus, SPI_DMA_DISABLED);
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "SPI bus of the AFE not available: %s", esp_err_to_name(err));
    return false;
  }
  // The GPIO interrupt service, as the tachometer installs it (whoever comes
  // first): its handlers also run while the flash is being written. The
  // library would otherwise install it without that. Its handler is in IRAM
  // (checked by tools/check_isr_iram.py).
  err = gpio_install_isr_service(ESP_INTR_FLAG_IRAM);
  if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) { // already installed is fine
    ESP_LOGE(TAG, "GPIO interrupt service not available: %s", esp_err_to_name(err));
    return false;
  }

  // The three settings of the current firmware (SPO2.cpp there, with the
  // reasons at length):
  // - HGAC on: with no probe both channels sit at the positive rail of the
  //   ADC, and the step when the probe is applied would swamp the estimators.
  // - Waveform for a screen in NORM_PI: centred, in [-1, +1], its amplitude
  //   following the perfusion index. The gain lives in the library.
  // - Band-pass of the waveform 0.5-20 Hz: it is taken at 50 Hz here, and the
  //   rule of the library is f_high <= 0.4 x rate.
  s_afe.setHgacEnable(true);
  s_afe.setPPGDispMode(AFE4490PPGDispMode::NORM_PI);
  s_afe.setPPGDispFilter(0.5f, 20.0f);

  // Configures the chip, attaches the DRDY interrupt, starts its tasks.
  s_afe.begin(AFE44XX_CS, AFE_ADC_READY);

  afe_wd_init(&s_wd, esp_log_timestamp());
  if (xTaskCreate(spo2Task, "spo2", kStackBytes, nullptr, kPriority, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "pulse oximetry task not started");
    return false;
  }
  s_started = true;
  ESP_LOGI(TAG, "pulse oximetry started: incunest_afe4490 %s, one sample every %u ms",
           INCUNEST_AFE4490_VERSION, static_cast<unsigned>(kPeriodMs));
  return true;
}

bool spo2SignalValid(void)
{
  portENTER_CRITICAL(&s_mux);
  const bool ok = s_has_sample && s_latest.probe_state == ProbeState::PROBE_APPLIED && s_latest.rsqi == 1;
  portEXIT_CRITICAL(&s_mux);
  return ok;
}

Spo2Reading spo2Reading(uint32_t *seq)
{
  portENTER_CRITICAL(&s_mux);
  const bool has        = s_has_sample;
  const AFE4490Data d   = s_latest;
  const uint32_t number = s_seq;
  portEXIT_CRITICAL(&s_mux);
  if (seq != nullptr) {
    *seq = number;
  }
  return has ? toReading(d) : spo2NoReading();
}

void spo2NoteLink(const Spo2LinkCounters &counters)
{
  portENTER_CRITICAL(&s_mux);
  s_link = counters;
  portEXIT_CRITICAL(&s_mux);
}

size_t spo2Json(char *buf, size_t len)
{
  portENTER_CRITICAL(&s_mux);
  const bool has              = s_has_sample;
  const AFE4490Data d         = s_latest;
  const uint32_t seq          = s_seq;
  const Spo2LinkCounters link = s_link;
  const uint32_t rate         = s_rate;
  const uint32_t stack        = s_stack_free;
  portEXIT_CRITICAL(&s_mux);
  const Spo2Reading r = has ? toReading(d) : spo2NoReading();

  char hr[16], spo2[16], pi[16], ppg[16], raw_spo2[16], raw_pi[16], hr1[16], hr2[16], hr3[16];
  putValue(hr, sizeof(hr), r.hr_disp, 1);
  putValue(spo2, sizeof(spo2), r.spo2_disp, 1);
  putValue(pi, sizeof(pi), r.pi_disp, 2);
  putValue(ppg, sizeof(ppg), r.ppg_disp, 3);
  putValue(raw_spo2, sizeof(raw_spo2), has ? d.spo2 : NAN, 1);
  putValue(raw_pi, sizeof(raw_pi), has ? d.pi : NAN, 2);
  putValue(hr1, sizeof(hr1), has ? d.hr1 : NAN, 1);
  putValue(hr2, sizeof(hr2), has ? d.hr2 : NAN, 1);
  putValue(hr3, sizeof(hr3), has ? d.hr3 : NAN, 1);

  const int n = snprintf(
      buf, len,
      "{\"started\":%s,\"lib\":\"%s\",\"reading\":%s,\"probe\":%u,\"hr\":%s,\"spo2\":%s,\"pi\":%s,"
      "\"ppg\":%s,\"raw\":{\"spo2\":%s,\"pi\":%s,\"hr1\":%s,\"hr2\":%s,\"hr3\":%s,\"rsqi\":%u,"
      "\"red\":%ld,\"ir\":%ld},\"diag\":\"0x%lX\",\"seq\":%lu,\"rate\":%lu,\"stalls\":%lu,"
      "\"sent\":{\"probe\":%lu,\"vit\":%lu,\"ppg\":%lu},\"stack_free\":%lu}",
      s_started ? "true" : "false", INCUNEST_AFE4490_VERSION, has ? "true" : "false",
      static_cast<unsigned>(r.probe), hr, spo2, pi, ppg, raw_spo2, raw_pi, hr1, hr2, hr3,
      static_cast<unsigned>(d.rsqi), static_cast<long>(d.led2), static_cast<long>(d.led1),
      static_cast<unsigned long>(d.diag_code), static_cast<unsigned long>(seq),
      static_cast<unsigned long>(rate), static_cast<unsigned long>(afe_wd_stalls(&s_wd)),
      static_cast<unsigned long>(link.probe_lines), static_cast<unsigned long>(link.vit_lines),
      static_cast<unsigned long>(link.ppg_lines), static_cast<unsigned long>(stack));
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}
