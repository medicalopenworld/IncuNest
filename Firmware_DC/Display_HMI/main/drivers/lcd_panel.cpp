#include "drivers/lcd_panel.h"

#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_rgb.h"
#include "esp_log.h"

#include "config/display_config.h"

namespace {

const char *TAG = "LCD";

esp_lcd_panel_handle_t s_panel = nullptr;
int s_bounce_lines             = 0;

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
