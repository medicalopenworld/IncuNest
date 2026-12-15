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
  constexpr size_t kStepBytes = static_cast<size_t>(DISPLAY_WIDTH) * 16 * sizeof(uint16_t);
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
