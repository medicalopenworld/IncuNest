#include "debug/screen_grab.h"

#include <cstring>

#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_lcd_panel_rgb.h"

#include "config/display_config.h"
#include "drivers/lcd_panel.h"
#include "tasks/UITask.h"

namespace {

constexpr size_t kFrameBytes =
    static_cast<size_t>(DISPLAY_WIDTH) * static_cast<size_t>(DISPLAY_HEIGHT) * sizeof(uint16_t);

uint16_t *s_copy = nullptr;

} // namespace

bool hmiScreenBenchHog(unsigned copies)
{
  esp_lcd_panel_handle_t panel = lcdPanelHandle();
  void *fb                     = nullptr;
  if (panel == nullptr || esp_lcd_rgb_panel_get_frame_buffer(panel, 1, &fb) != ESP_OK ||
      fb == nullptr) {
    return false;
  }
  if (s_copy == nullptr) {
    s_copy = static_cast<uint16_t *>(heap_caps_malloc(kFrameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (s_copy == nullptr) {
      return false;
    }
  }
  for (unsigned i = 0; i < copies; i++) {
    memcpy(s_copy, fb, kFrameBytes);
  }
  return true;
}

const uint16_t *hmiScreenGrab(int *width, int *height)
{
  esp_lcd_panel_handle_t panel = lcdPanelHandle();
  if (panel == nullptr || width == nullptr || height == nullptr) {
    return nullptr;
  }
  void *fb = nullptr;
  if (esp_lcd_rgb_panel_get_frame_buffer(panel, 1, &fb) != ESP_OK || fb == nullptr) {
    return nullptr;
  }
  if (s_copy == nullptr) {
    // Never from internal RAM: the bounce buffers of the panel live there.
    s_copy = static_cast<uint16_t *>(heap_caps_malloc(kFrameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (s_copy == nullptr) {
      return nullptr;
    }
  }
  // LVGL writes into the frame buffer only from its flush, which runs under
  // this lock: the copy is one whole frame.
  //
  // In steps, with a pause between them: the panel reads the same frame
  // buffer out of PSRAM, 24 lines at a time, and one 750 kB copy in a row left
  // it without data and the image shifted for good (bench, 2026-12-15). The
  // transfer is restarted afterwards anyway, in case a refill was missed all
  // the same: through the net of the panel, which does it in a VSYNC that
  // comes in time (a restart done late shifted the image for good too).
  //
  // Four lines a step: with sixteen the panel still lost whole frames (21 in
  // ten copies, interrupts up to 14 ms late); with four, none, and the copy
  // stays within the 0.4 ms the refill has to spare (bench, 2026-12-15). What
  // still makes the picture flicker during a screenshot is not this copy but
  // the second the 768 kB take to leave by WiFi (refills 0.3 to 1 ms late in
  // half of the frames): a cost of this bench tool, left as it is.
  constexpr size_t kStepBytes = static_cast<size_t>(DISPLAY_WIDTH) * 4 * sizeof(uint16_t);
  LVGL_Lock();
  for (size_t off = 0; off < kFrameBytes; off += kStepBytes) {
    const size_t n = kFrameBytes - off < kStepBytes ? kFrameBytes - off : kStepBytes;
    memcpy(reinterpret_cast<uint8_t *>(s_copy) + off, static_cast<const uint8_t *>(fb) + off, n);
    vTaskDelay(1);
  }
  LVGL_Unlock();
  lcdPanelRequestRestart();
  *width  = DISPLAY_WIDTH;
  *height = DISPLAY_HEIGHT;
  return s_copy;
}
