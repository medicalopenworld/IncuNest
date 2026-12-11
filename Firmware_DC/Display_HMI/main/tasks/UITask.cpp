#include "tasks/UITask.h"

#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"

#include "config/display_config.h"
#include "drivers/backlight.h"
#include "drivers/gt911.h"
#include "drivers/lcd_panel.h"
#include "ui/main_screen.h"

namespace {

const char *TAG = "UI";

constexpr uint32_t kStackBytes   = 8192;
constexpr UBaseType_t kPriority  = 2;
constexpr BaseType_t kCore       = 1;
constexpr TickType_t kLoopPeriod = pdMS_TO_TICKS(5);

// LVGL draws into this buffer, a sixteenth of the screen, and my_disp_flush()
// copies it to the frame buffer. Static, in internal RAM, as in the current
// firmware.
constexpr int COLOR_DIVISOR = 16;
lv_color_t disp_draw_buf[DISPLAY_WIDTH * DISPLAY_HEIGHT / COLOR_DIVISOR];
lv_disp_draw_buf_t draw_buf;
lv_disp_drv_t disp_drv;
lv_indev_drv_t indev_drv;

SemaphoreHandle_t s_lvgl_lock  = nullptr;
volatile bool s_lcd_ready      = false;
volatile bool s_ui_ready       = false;
UiStatus s_status              = {};

void my_disp_flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p)
{
  esp_lcd_panel_draw_bitmap(lcdPanelHandle(), area->x1, area->y1, area->x2 + 1, area->y2 + 1,
                            color_p);
  lv_disp_flush_ready(disp);
}

void my_touchpad_read(lv_indev_drv_t *, lv_indev_data_t *data)
{
  Gt911Point point = {};
  gt911Read(&point);
  data->state = point.touched ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
  if (point.touched) {
    // The controller already reports in screen coordinates on this board.
    data->point.x = static_cast<lv_coord_t>(point.x);
    data->point.y = static_cast<lv_coord_t>(point.y);
  }
}

void UI_Task(void *)
{
  s_status.backlight_ok = backlightInit();

  const esp_err_t err   = lcdPanelInit();
  s_status.panel_ok     = (err == ESP_OK);
  s_status.bounce_lines = lcdPanelBounceLines();
  s_lcd_ready           = true;
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "no panel (%s): the user interface does not start", esp_err_to_name(err));
    vTaskDelete(nullptr);
    return;
  }

  lv_init();
  s_status.touch_ok = gt911Init();

  lv_disp_draw_buf_init(&draw_buf, disp_draw_buf, nullptr,
                        sizeof(disp_draw_buf) / sizeof(disp_draw_buf[0]));
  lv_disp_drv_init(&disp_drv);
  disp_drv.hor_res  = DISPLAY_WIDTH;
  disp_drv.ver_res  = DISPLAY_HEIGHT;
  disp_drv.flush_cb = my_disp_flush;
  disp_drv.draw_buf = &draw_buf;
  lv_disp_drv_register(&disp_drv);

  lv_indev_drv_init(&indev_drv);
  indev_drv.type    = LV_INDEV_TYPE_POINTER;
  indev_drv.read_cb = my_touchpad_read;
  lv_indev_drv_register(&indev_drv);

  MainScreen_Create();
  s_ui_ready = true;
  ESP_LOGI(TAG, "user interface started (touch %s)", s_status.touch_ok ? "ok" : "MISSING");

  for (;;) {
    LVGL_Lock();
    lv_timer_handler();
    LVGL_Unlock();
    vTaskDelay(kLoopPeriod);
  }
}

} // namespace

void UI_Start(void)
{
  s_lvgl_lock = xSemaphoreCreateRecursiveMutex();
  if (s_lvgl_lock == nullptr ||
      xTaskCreatePinnedToCore(UI_Task, "ui", kStackBytes, nullptr, kPriority, nullptr, kCore) !=
          pdPASS) {
    ESP_LOGE(TAG, "user-interface task not started");
    s_lcd_ready = true; // nobody has to wait for a panel that will not come
  }
}

bool UI_IsLcdPanelReady(void)
{
  return s_lcd_ready;
}

bool UI_IsReady(void)
{
  return s_ui_ready;
}

UiStatus UI_Status(void)
{
  return s_status;
}

void LVGL_Lock(void)
{
  xSemaphoreTakeRecursive(s_lvgl_lock, portMAX_DELAY);
}

void LVGL_Unlock(void)
{
  xSemaphoreGiveRecursive(s_lvgl_lock);
}
