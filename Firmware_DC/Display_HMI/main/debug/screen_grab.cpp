#include "debug/screen_grab.h"

#include <cstring>

#include "esp_heap_caps.h"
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
  LVGL_Lock();
  memcpy(s_copy, fb, kFrameBytes);
  LVGL_Unlock();
  *width  = DISPLAY_WIDTH;
  *height = DISPLAY_HEIGHT;
  return s_copy;
}
