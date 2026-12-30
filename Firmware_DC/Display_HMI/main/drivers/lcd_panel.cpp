#include "drivers/lcd_panel.h"

#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"

#include <atomic>

#include "config/display_config.h"
#include "disp_lcd_sync.h"

namespace {

const char *TAG = "LCD";

esp_lcd_panel_handle_t s_panel = nullptr;
int s_bounce_lines             = 0;

// One frame of the stream: every pixel clock of it, blanking included.
constexpr uint32_t kFramePclk =
    static_cast<uint32_t>(DISPLAY_WIDTH + DISPLAY_HSYNC_FRONT_PORCH + DISPLAY_HSYNC_PULSE_WIDTH +
                          DISPLAY_HSYNC_BACK_PORCH) *
    static_cast<uint32_t>(DISPLAY_HEIGHT + DISPLAY_VSYNC_FRONT_PORCH + DISPLAY_VSYNC_PULSE_WIDTH +
                          DISPLAY_VSYNC_BACK_PORCH);
constexpr uint32_t kFrameUs =
    static_cast<uint32_t>(static_cast<uint64_t>(kFramePclk) * 1000000ull / DISPLAY_FREQ_WRITE);

// One line of the stream, and what goes by between two refills of the
// bounce buffers.
constexpr uint32_t kLinePclk = static_cast<uint32_t>(
    DISPLAY_WIDTH + DISPLAY_HSYNC_FRONT_PORCH + DISPLAY_HSYNC_PULSE_WIDTH + DISPLAY_HSYNC_BACK_PORCH);

DispLcdSync s_sync(kFramePclk, DISPLAY_FREQ_WRITE, kLinePclk * BOUNCE_BUF_LINES);

// Bench aids (lcdPanelBenchNet, lcdPanelBenchRestarts, lcdPanelBenchShift,
// lcdPanelBenchHard).
std::atomic<bool> s_net_on{true};
std::atomic<uint32_t> s_bench_left{0};
std::atomic<uint32_t> s_bench_period_ms{0};
uint32_t s_bench_last_ms = 0;

// Bench trace of the VSYNC interrupts (lcdPanelTrace).
int16_t s_trace_delta[kLcdTraceLen];
uint8_t s_trace_restart[kLcdTraceLen];
uint16_t s_trace_gap[kLcdTraceLen];
// Bench orders: the picture shifted on purpose (lcdPanelBenchShift) and the
// transfer started from scratch (lcdPanelBenchHard).
std::atomic<uint32_t> s_bench_shift_us{0};
std::atomic<uint32_t> s_bench_shift_left{0};
std::atomic<bool> s_bench_hard{false};

// Starts the transfer to the panel from scratch, as at power-up: controller
// stopped and reset, both bounce buffers filled, DMA and controller started.
// The picture is in its place by construction, whenever it is done.
//
// Done inside the interrupt of a refill (this is called from there): no
// other refill can be waiting then (the next one is a millisecond away and
// the DMA is reset before it), so none slips in after the start and leaves
// the refills one buffer ahead (seen 3 times in 18 when done from a task:
// gdma_reset does not clear a pending interrupt). The restart asked for on
// top is done by the driver at the first VSYNC of the new frame, before any
// pixel: it sets its count of refills, which says which buffer is next,
// back to zero.
//
// esp_lcd_panel_init is not declared safe for an interrupt. In ESP-IDF 6.0.3
// (read again on the move from 6.0.1: rgb_panel_init and the restart path are
// the same code) what it does for an RGB panel is write registers of the
// controller inside short critical sections, fill the two bounce buffers and
// start the DMA (rgb_panel_init in esp_lcd_panel_rgb.c; no power management
// lock here, CONFIG_PM_ENABLE is off): nothing that waits. To be read again
// with every new version of ESP-IDF. It keeps the interrupts of this core off
// for 1.35 ms (bench, with 6.0.1), as two refills do: a last resort, not a
// routine.
void hardRestartFromRefill(esp_lcd_panel_handle_t panel)
{
  esp_lcd_panel_init(panel); // 1.35 ms on the bench: two refills and the registers
  esp_lcd_rgb_panel_restart(panel);
  s_sync.hardRestarted();
}
int64_t s_trace_prev_us = 0;
std::atomic<uint32_t> s_trace_n{0};

// esp_lcd_rgb_panel_restart() is called from the VSYNC interrupt below. It
// takes the spinlock of the panel with portENTER_CRITICAL, which on this port
// is the same call from a task and from an interrupt unless the compliance
// check is on.
#ifdef CONFIG_FREERTOS_CHECK_PORT_CRITICAL_COMPLIANCE
#error "lcd_panel.cpp restarts the panel from its VSYNC interrupt: not with this option"
#endif

// Interrupts of the panel. Not IRAM-safe, like the interrupt of the driver
// itself (CONFIG_LCD_RGB_ISR_IRAM_SAFE is off: the program runs from PSRAM
// and the cache stays on).
//
// The driver calls this at the start of its VSYNC interrupt and looks at the
// restart flag right after, in the same interrupt: a restart asked for here
// is done now, and here it is known whether "now" is in time.
bool on_vsync(esp_lcd_panel_handle_t panel, const esp_lcd_rgb_panel_event_data_t *, void *)
{
  const int64_t now  = esp_timer_get_time();
  const bool restart = s_sync.vsync(now) && s_net_on.load(std::memory_order_relaxed);
  if (restart) {
    esp_lcd_rgb_panel_restart(panel);
  }
  const uint32_t left = s_bench_shift_left.load(std::memory_order_relaxed);
  if (left > 0) {
    s_bench_shift_left.store(left - 1, std::memory_order_relaxed);
    esp_rom_delay_us(s_bench_shift_us.load(std::memory_order_relaxed));
    esp_lcd_rgb_panel_restart(panel);
  }
  int64_t d = now - s_trace_prev_us - static_cast<int64_t>(kFrameUs);
  d         = d > 30000 ? 30000 : d < -30000 ? -30000 : d;
  const uint32_t i   = s_trace_n.load(std::memory_order_relaxed);
  s_trace_delta[i % kLcdTraceLen]   = static_cast<int16_t>(d);
  s_trace_restart[i % kLcdTraceLen] = restart ? 1 : 0;
  s_trace_gap[i % kLcdTraceLen]     = static_cast<uint16_t>(s_sync.gapUs());
  s_trace_prev_us                   = now;
  s_trace_n.store(i + 1, std::memory_order_relaxed);
  return false;
}

bool on_frame_done(esp_lcd_panel_handle_t panel, const esp_lcd_rgb_panel_event_data_t *, void *)
{
  const bool hard = s_sync.frameDone(esp_timer_get_time()) && s_net_on.load(std::memory_order_relaxed);
  if (hard || s_bench_hard.exchange(false, std::memory_order_relaxed)) {
    hardRestartFromRefill(panel);
  }
  return false;
}

} // namespace

esp_err_t lcdPanelInit(void)
{
  esp_lcd_rgb_panel_config_t cfg = {};
  cfg.clk_src           = LCD_CLK_SRC_DEFAULT;
  cfg.timings.pclk_hz   = DISPLAY_FREQ_WRITE;
  cfg.timings.h_res     = DISPLAY_WIDTH;
  cfg.timings.v_res     = DISPLAY_HEIGHT;
  cfg.timings.hsync_pulse_width = DISPLAY_HSYNC_PULSE_WIDTH;
  cfg.timings.hsync_back_porch  = DISPLAY_HSYNC_BACK_PORCH;
  cfg.timings.hsync_front_porch = DISPLAY_HSYNC_FRONT_PORCH;
  cfg.timings.vsync_pulse_width = DISPLAY_VSYNC_PULSE_WIDTH;
  cfg.timings.vsync_back_porch  = DISPLAY_VSYNC_BACK_PORCH;
  cfg.timings.vsync_front_porch = DISPLAY_VSYNC_FRONT_PORCH;
  cfg.timings.flags.hsync_idle_low  = !DISPLAY_HSYNC_POLARITY;
  cfg.timings.flags.vsync_idle_low  = !DISPLAY_VSYNC_POLARITY;
  cfg.timings.flags.pclk_idle_high  = DISPLAY_PCLK_IDLE_HIGH;
  cfg.timings.flags.pclk_active_neg = DISPLAY_PCLK_ACTIVE_NEG;
  cfg.timings.flags.de_idle_high    = DISPLAY_DE_IDLE_HIGH;

  cfg.data_width            = 16; // RGB565
  cfg.num_fbs               = 1;
  cfg.dma_burst_size        = 64; // psram_trans_align of the current firmware
  cfg.flags.fb_in_psram     = 1;
  cfg.flags.bb_invalidate_cache = 0;

  const gpio_num_t data[16] = {
      DISPLAY_PIN_B0, DISPLAY_PIN_B1, DISPLAY_PIN_B2, DISPLAY_PIN_B3, DISPLAY_PIN_B4, DISPLAY_PIN_G0,
      DISPLAY_PIN_G1, DISPLAY_PIN_G2, DISPLAY_PIN_G3, DISPLAY_PIN_G4, DISPLAY_PIN_G5, DISPLAY_PIN_R0,
      DISPLAY_PIN_R1, DISPLAY_PIN_R2, DISPLAY_PIN_R3, DISPLAY_PIN_R4,
  };
  for (int i = 0; i < 16; i++) {
    cfg.data_gpio_nums[i] = data[i];
  }
  cfg.hsync_gpio_num = DISPLAY_PIN_HSYNC;
  cfg.vsync_gpio_num = DISPLAY_PIN_VSYNC;
  cfg.de_gpio_num    = DISPLAY_PIN_DE;
  cfg.pclk_gpio_num  = DISPLAY_PIN_PCLK;
  cfg.disp_gpio_num  = GPIO_NUM_NC; // no separate enable pin

  // The driver asks for the two bounce buffers in DMA-capable internal RAM,
  // each as one block. If there is not enough, try with fewer lines rather
  // than leave the device without a screen: fewer lines only means flicker
  // under load. 0 = no bounce buffer (DMA straight from PSRAM), last resort.
  static const int kBounceLadder[] = {BOUNCE_BUF_LINES, 16, 12, 8, 0};
  esp_err_t err = ESP_ERR_NO_MEM;
  for (const int lines : kBounceLadder) {
    cfg.bounce_buffer_size_px = static_cast<size_t>(DISPLAY_WIDTH) * static_cast<size_t>(lines);
    err                       = esp_lcd_new_rgb_panel(&cfg, &s_panel);
    if (err == ESP_OK) {
      s_bounce_lines = lines;
      break;
    }
    ESP_LOGW(TAG, "bounce buffer of %d lines refused (%s): trying fewer", lines,
             esp_err_to_name(err));
  }
  if (err != ESP_OK) {
    s_panel = nullptr;
    return err;
  }
  s_sync.setRefill(kLinePclk * static_cast<uint32_t>(s_bounce_lines));
  esp_lcd_rgb_panel_event_callbacks_t cbs = {};
  cbs.on_vsync                            = on_vsync;
  cbs.on_frame_buf_complete               = on_frame_done;
  if (esp_lcd_rgb_panel_register_event_callbacks(s_panel, &cbs, nullptr) != ESP_OK) {
    // The picture is shown all the same; only the net is missing.
    ESP_LOGE(TAG, "no VSYNC callback: the picture is not watched");
  }
  err = esp_lcd_panel_reset(s_panel);
  if (err == ESP_OK) {
    err = esp_lcd_panel_init(s_panel);
  }
  if (err != ESP_OK) {
    return err;
  }
  ESP_LOGI(TAG, "RGB panel %dx%d at %u Hz, bounce buffer of %d lines, internal RAM free %u",
           DISPLAY_WIDTH, DISPLAY_HEIGHT, static_cast<unsigned>(DISPLAY_FREQ_WRITE), s_bounce_lines,
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
  return ESP_OK;
}

esp_lcd_panel_handle_t lcdPanelHandle(void)
{
  return s_panel;
}

int lcdPanelBounceLines(void)
{
  return s_bounce_lines;
}

void lcdPanelPoll(uint32_t now_ms)
{
  s_sync.poll(now_ms);
  if (s_bench_left.load(std::memory_order_relaxed) > 0 &&
      now_ms - s_bench_last_ms >= s_bench_period_ms.load(std::memory_order_relaxed)) {
    s_bench_last_ms = now_ms;
    s_bench_left.fetch_sub(1, std::memory_order_relaxed);
    lcdPanelRequestRestart();
  }
}

void lcdPanelRequestRestart(void)
{
  s_sync.request();
  if (!s_net_on.load(std::memory_order_relaxed) && s_panel != nullptr) {
    esp_lcd_rgb_panel_restart(s_panel); // bench: as before the net
  }
}

void lcdPanelBenchNet(bool on)
{
  s_net_on.store(on, std::memory_order_relaxed);
  if (on) {
    s_sync.request();
  }
}

void lcdPanelBenchRestarts(uint32_t count, uint32_t period_ms)
{
  s_bench_period_ms.store(period_ms, std::memory_order_relaxed);
  s_bench_left.store(count, std::memory_order_relaxed);
}

void lcdPanelBenchHard(void)
{
  s_bench_hard.store(true, std::memory_order_relaxed);
}

void lcdPanelBenchShift(uint32_t late_us, uint32_t frames)
{
  s_bench_shift_us.store(late_us, std::memory_order_relaxed);
  s_bench_shift_left.store(frames, std::memory_order_relaxed);
}

int lcdPanelTrace(int16_t *delta_us, uint8_t *restarted, uint16_t *gap_us, int max)
{
  // Read while the interrupt writes: a bench aid, an entry may be torn.
  const uint32_t n = s_trace_n.load(std::memory_order_relaxed);
  int count        = n < static_cast<uint32_t>(kLcdTraceLen) ? static_cast<int>(n) : kLcdTraceLen;
  count            = count > max ? max : count;
  for (int k = 0; k < count; k++) {
    const uint32_t i = (n - static_cast<uint32_t>(count) + static_cast<uint32_t>(k)) % kLcdTraceLen;
    delta_us[k]      = s_trace_delta[i];
    restarted[k]     = s_trace_restart[i];
    gap_us[k]        = s_trace_gap[i];
  }
  return count;
}

LcdSyncStatus lcdPanelSyncStatus(void)
{
  const DispLcdSync::Stats st = s_sync.stats();
  return {st.frames,     st.done,    st.late,       st.worst_late_us, st.restarts,
          st.requests,   st.mismatches, st.skipped, st.ref_resets,    st.shifted,
          st.hards,      st.gap_us,  st.gap_ref_us, st.pending};
}
