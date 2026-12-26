#include "tasks/UITask.h"

#include <atomic>

#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lvgl.h"

#include "config/display_config.h"
#include "drivers/gt911.h"
#include "drivers/lcd_panel.h"
#include "drivers/stc8.h"
#include "system/disp_fs.h"
#include "system/trend_persist.h"
#include "ui/trend_dialog.h"
#include "ui/ui_root.h"

namespace {

const char *TAG = "UI";

// 12 kB: LVGL draws on this stack (masks, labels with wrapping) and the
// refresh formats numbers with snprintf. The snapshot of the link, the
// largest object of the screens, is static and not on it.
constexpr uint32_t kStackBytes = 12288;
// Below the link task (priority 6, CommTask.cpp) and the buzzer it drives
// (decision A10 of the plan): a busy screen must not delay the reading of the
// board or the display's own link-lost signal.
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

SemaphoreHandle_t s_lvgl_lock = nullptr;
volatile bool s_lcd_ready     = false;
volatile bool s_ui_ready      = false;
UiStatus s_status             = {};
std::atomic<uint32_t> s_loop_count{0};

void my_disp_flush(lv_disp_drv_t *disp, const lv_area_t *area, lv_color_t *color_p)
{
  const int64_t t0 = esp_timer_get_time();
  esp_lcd_panel_draw_bitmap(lcdPanelHandle(), area->x1, area->y1, area->x2 + 1, area->y2 + 1,
                            color_p);
  s_status.flush_sum_us += static_cast<uint32_t>(esp_timer_get_time() - t0);
  lv_disp_flush_ready(disp);
}

// Called by LVGL at the end of every refresh, inside lv_timer_handler() on
// this task: the only writer of these fields.
void my_disp_monitor(lv_disp_drv_t *, uint32_t time_ms, uint32_t px)
{
  s_status.refr_count++;
  s_status.refr_last_ms = time_ms;
  s_status.refr_last_px = px;
  if (time_ms > s_status.refr_max_ms) {
    s_status.refr_max_ms = time_ms;
    s_status.refr_max_px = px;
  }
  s_status.refr_sum_ms += time_ms;
  s_status.refr_sum_kpx += px / 1000u;
}

// The touch controller is read by the loop of this task, outside the LVGL
// lock (ARQ-LOCK-001 of the plan: no I2C under the lock; the bus is shared
// with the STC8, whose writes may retry for hundreds of milliseconds). LVGL's
// input callback, which runs inside lv_timer_handler() with the lock held,
// only takes the last point read.
Gt911Point s_touch = {false, 0, 0};

// LVGL polls its input every LV_INDEV_DEF_READ_PERIOD (10 ms); reading the
// controller every second loop of 5 ms gives it a fresh point each time.
constexpr uint32_t kTouchEveryLoops = 2;

// Bench aids: written by the HTTP task, read by this one.
std::atomic<uint32_t> s_bench_touch_xy{0};      // x << 16 | y
std::atomic<int64_t> s_bench_touch_until_us{0}; // esp_timer time, 0 = none
// A drag moves the finger from s_bench_touch_xy to s_bench_drag_to_xy between
// s_bench_drag_from_us and s_bench_touch_until_us (from 0: a plain touch).
std::atomic<uint32_t> s_bench_drag_to_xy{0};
std::atomic<int64_t> s_bench_drag_from_us{0};
std::atomic<uint32_t> s_bench_freeze_ms{0};
std::atomic<int> s_bench_marks{-1}; // 1 = show, 0 = hide, -1 = nothing asked
// Bench write to the filesystem (UI_BenchFsWrite): kB still to write, the gap
// between two blocks of 4 kB, and the file being written.
std::atomic<uint32_t> s_bench_fs_kb{0};
std::atomic<uint32_t> s_bench_fs_gap_ms{0};
DispFsAtomicWriter s_bench_fs_writer;
uint32_t s_bench_fs_left   = 0;
uint32_t s_bench_fs_last   = 0;
uint32_t s_bench_fs_worst  = 0;
uint32_t s_bench_fs_blocks = 0;

// One pass of the filesystem, outside the LVGL lock: mount (never formats),
// a step of the deferred format, a slice of the persistence of the trend, and
// the bench write, one block of 4 kB per pass at most.
void storagePass(int64_t mono_ms)
{
  const uint32_t now_ms = static_cast<uint32_t>(mono_ms);
  if (dispFsState() == DispFsState::Unmounted) {
    dispFsBegin();
  }
  // What the last refresh of the trend saw (same task): the I/O rule is the
  // same for the format and for the trend (no alarm, link alive).
  const TrendPersistInput persist = TrendDialog_PersistInput();
  dispFsService(persist.io_allowed, now_ms);
  if (TrendPersist_Service(persist, mono_ms, now_ms)) {
    TrendDialog_NoteRestored();
  }
  const uint32_t asked = s_bench_fs_kb.exchange(0, std::memory_order_relaxed);
  if (asked > 0 && !s_bench_fs_writer.isOpen()) {
    if (s_bench_fs_writer.begin("/bench.bin")) {
      s_bench_fs_left   = (asked + 3) / 4;
      s_bench_fs_last   = now_ms - s_bench_fs_gap_ms.load(std::memory_order_relaxed);
      s_bench_fs_worst  = 0;
      s_bench_fs_blocks = 0;
    } else {
      ESP_LOGW(TAG, "bench write: filesystem not mounted");
    }
  }
  if (!s_bench_fs_writer.isOpen() ||
      now_ms - s_bench_fs_last < s_bench_fs_gap_ms.load(std::memory_order_relaxed)) {
    return;
  }
  if (s_bench_fs_left > 0) {
    static uint8_t block[4096];
    for (size_t i = 0; i < sizeof(block); i++) {
      block[i] = static_cast<uint8_t>(i + s_bench_fs_blocks);
    }
    const int64_t t0 = esp_timer_get_time();
    const size_t w   = s_bench_fs_writer.write(block, sizeof(block));
    const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - t0);
    s_bench_fs_worst  = us > s_bench_fs_worst ? us : s_bench_fs_worst;
    s_bench_fs_blocks++;
    s_bench_fs_left--;
    s_bench_fs_last = now_ms;
    if (w != sizeof(block)) {
      ESP_LOGW(TAG, "bench write: block %u short", static_cast<unsigned>(s_bench_fs_blocks));
      s_bench_fs_writer.abort();
    }
    return;
  }
  const int64_t t0  = esp_timer_get_time();
  const bool ok     = s_bench_fs_writer.commit();
  const uint32_t us = static_cast<uint32_t>(esp_timer_get_time() - t0);
  dispFsRemove("/bench.bin");
  ESP_LOGI(TAG, "bench write: %u blocks of 4 kB, worst block %u us, commit %u us (%s)",
           static_cast<unsigned>(s_bench_fs_blocks), static_cast<unsigned>(s_bench_fs_worst),
           static_cast<unsigned>(us), ok ? "ok" : "FAILED");
}

// Bench only ("lcdmarks on|off"): an L in each corner of the panel, flush
// with its edges, on the system layer (over everything else). Each arm is a
// line of 1 pixel on the outermost row or column, 2 dark pixels and a line
// of 3: a picture shifted by a single pixel loses the thin line on one side,
// which the eye tells at once and a screenshot never shows (it reads the
// frame buffer, not the glass). Called by the interface task, LVGL locked.
void bench_marks(bool on)
{
  constexpr lv_coord_t kArm = 40, kThick = 6;
  static lv_obj_t *s_marks = nullptr;
  if (s_marks == nullptr) {
    if (!on) {
      return;
    }
    s_marks = lv_obj_create(lv_layer_sys());
    lv_obj_remove_style_all(s_marks);
    lv_obj_set_size(s_marks, DISPLAY_WIDTH, DISPLAY_HEIGHT);
    lv_obj_clear_flag(s_marks, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    const auto rect = [](lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h, uint32_t rgb) {
      lv_obj_t *r = lv_obj_create(s_marks);
      lv_obj_remove_style_all(r);
      lv_obj_set_pos(r, x, y);
      lv_obj_set_size(r, w, h);
      lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_PART_MAIN);
      lv_obj_set_style_bg_color(r, lv_color_hex(rgb), LV_PART_MAIN);
      lv_obj_clear_flag(r, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
    };
    constexpr lv_coord_t kW = DISPLAY_WIDTH, kH = DISPLAY_HEIGHT;
    // The dark grounds first, the lines over them.
    for (int pass = 0; pass < 2; pass++) {
      for (int corner = 0; corner < 4; corner++) {
        const bool right = (corner & 1) != 0, bottom = (corner & 2) != 0;
        const lv_coord_t ax = right ? kW - kArm : 0, ay = bottom ? kH - kArm : 0;
        const lv_coord_t tx = right ? kW - kThick : 0, ty = bottom ? kH - kThick : 0;
        if (pass == 0) {
          rect(ax, ty, kArm, kThick, 0x000000);
          rect(tx, ay, kThick, kArm, 0x000000);
        } else {
          rect(ax, bottom ? kH - 1 : 0, kArm, 1, 0xFF0000);
          rect(ax, bottom ? kH - kThick : 3, kArm, 3, 0xFF0000);
          rect(right ? kW - 1 : 0, ay, 1, kArm, 0xFF0000);
          rect(right ? kW - kThick : 3, ay, 3, kArm, 0xFF0000);
        }
      }
    }
  }
  if (on) {
    lv_obj_clear_flag(s_marks, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_add_flag(s_marks, LV_OBJ_FLAG_HIDDEN);
  }
}

void my_touchpad_read(lv_indev_drv_t *, lv_indev_data_t *data)
{
  data->state = s_touch.touched ? LV_INDEV_STATE_PR : LV_INDEV_STATE_REL;
  if (s_touch.touched) {
    // The controller already reports in screen coordinates on this board.
    data->point.x = static_cast<lv_coord_t>(s_touch.x);
    data->point.y = static_cast<lv_coord_t>(s_touch.y);
  }
}

void UI_Task(void *)
{
  const esp_err_t err   = lcdPanelInit();
  s_status.panel_ok     = (err == ESP_OK);
  s_status.bounce_lines = lcdPanelBounceLines();
  s_lcd_ready           = true;
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "no panel (%s): the user interface does not start", esp_err_to_name(err));
    vTaskDelete(nullptr);
    return;
  }

  // Outside the LVGL lock: I2C.
  s_status.touch_ok = gt911Init();

  LVGL_Lock();
  lv_init();
  lv_disp_draw_buf_init(&draw_buf, disp_draw_buf, nullptr,
                        sizeof(disp_draw_buf) / sizeof(disp_draw_buf[0]));
  lv_disp_drv_init(&disp_drv);
  disp_drv.hor_res  = DISPLAY_WIDTH;
  disp_drv.ver_res  = DISPLAY_HEIGHT;
  disp_drv.flush_cb   = my_disp_flush;
  disp_drv.monitor_cb = my_disp_monitor;
  disp_drv.draw_buf   = &draw_buf;
  lv_disp_drv_register(&disp_drv);

  lv_indev_drv_init(&indev_drv);
  indev_drv.type    = LV_INDEV_TYPE_POINTER;
  indev_drv.read_cb = my_touchpad_read;
  lv_indev_drv_register(&indev_drv);

  UiRoot_Create();
  // Draw the first frame before the light comes on: no flash of whatever the
  // frame buffer held at power-up.
  lv_refr_now(nullptr);
  LVGL_Unlock();

  // The STC8 was set up by app_main (stc8Init(), before this task starts,
  // which also switches the backlight on). Switching it on again here is
  // harmless and makes the status say whether it answered. I2C with retries:
  // outside the LVGL lock (ARQ-LOCK-001 of the plan).
  s_status.backlight_ok = stc8Backlight(true);

  s_ui_ready = true;
  ESP_LOGI(TAG, "user interface started (touch %s, backlight %s)",
           s_status.touch_ok ? "ok" : "MISSING", s_status.backlight_ok ? "ok" : "MISSING");

  for (uint32_t loop = 0;; loop++) {
    if (loop % kTouchEveryLoops == 0) {
      // Filtered by the driver: a finger is released only after 3 reads
      // without it (stage D1).
      gt911Read(&s_touch);
      if (esp_timer_get_time() < s_bench_touch_until_us.load(std::memory_order_relaxed)) {
        const uint32_t xy  = s_bench_touch_xy.load(std::memory_order_relaxed);
        int x              = static_cast<int>(xy >> 16), y = static_cast<int>(xy & 0xFFFF);
        const int64_t from = s_bench_drag_from_us.load(std::memory_order_relaxed);
        if (from != 0) {
          const int64_t until = s_bench_touch_until_us.load(std::memory_order_relaxed);
          const int64_t now   = esp_timer_get_time();
          const uint32_t to   = s_bench_drag_to_xy.load(std::memory_order_relaxed);
          const int64_t span  = until - from > 0 ? until - from : 1;
          const int64_t done  = now - from;
          x += static_cast<int>((static_cast<int>(to >> 16) - x) * done / span);
          y += static_cast<int>((static_cast<int>(to & 0xFFFF) - y) * done / span);
        }
        s_touch = {true, static_cast<uint16_t>(x), static_cast<uint16_t>(y)};
      }
    }
    const uint32_t freeze = s_bench_freeze_ms.exchange(0, std::memory_order_relaxed);
    if (freeze > 0) {
      vTaskDelay(pdMS_TO_TICKS(freeze));
    }
    LVGL_Lock();
    const int marks = s_bench_marks.exchange(-1, std::memory_order_relaxed);
    if (marks >= 0) {
      bench_marks(marks != 0);
    }
    lv_timer_handler();
    LVGL_Unlock();
    // Counted after a whole pass: if lv_timer_handler() hangs, the count
    // stops and the board can tell (HMI,HB,<n>).
    s_loop_count.fetch_add(1, std::memory_order_relaxed);
    // The net that keeps the picture of the panel in its place.
    lcdPanelPoll(static_cast<uint32_t>(esp_timer_get_time() / 1000));
    storagePass(esp_timer_get_time() / 1000);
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

void UI_BenchTouch(uint16_t x, uint16_t y, uint32_t ms)
{
  s_bench_drag_from_us.store(0, std::memory_order_relaxed);
  s_bench_touch_xy.store((static_cast<uint32_t>(x) << 16) | y, std::memory_order_relaxed);
  s_bench_touch_until_us.store(esp_timer_get_time() + static_cast<int64_t>(ms) * 1000,
                               std::memory_order_relaxed);
}

void UI_BenchDrag(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1, uint32_t ms)
{
  const int64_t now = esp_timer_get_time();
  s_bench_touch_xy.store((static_cast<uint32_t>(x0) << 16) | y0, std::memory_order_relaxed);
  s_bench_drag_to_xy.store((static_cast<uint32_t>(x1) << 16) | y1, std::memory_order_relaxed);
  s_bench_drag_from_us.store(now, std::memory_order_relaxed);
  s_bench_touch_until_us.store(now + static_cast<int64_t>(ms) * 1000, std::memory_order_relaxed);
}

void UI_BenchFreeze(uint32_t ms)
{
  s_bench_freeze_ms.store(ms, std::memory_order_relaxed);
}

void UI_BenchFsWrite(uint32_t kb, uint32_t gap_ms)
{
  s_bench_fs_gap_ms.store(gap_ms, std::memory_order_relaxed);
  s_bench_fs_kb.store(kb, std::memory_order_relaxed);
}

void UI_BenchMarks(bool on)
{
  s_bench_marks.store(on ? 1 : 0, std::memory_order_relaxed);
}

uint32_t UI_LoopCount(void)
{
  return s_loop_count.load(std::memory_order_relaxed);
}

void LVGL_Lock(void)
{
  xSemaphoreTakeRecursive(s_lvgl_lock, portMAX_DELAY);
}

void LVGL_Unlock(void)
{
  xSemaphoreGiveRecursive(s_lvgl_lock);
}
