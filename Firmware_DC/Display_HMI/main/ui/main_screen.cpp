#include "ui/main_screen.h"

#include <cstdio>
#include <cstring>
#include <ctime>

#include "esp_app_desc.h"
#include "lvgl.h"

#include "drivers/gt911.h"
#include "protocol/CommTask.h"

namespace {

constexpr uint32_t kRefreshMs = 250;

const lv_color_t kBackground = lv_color_hex(0x101820);
const lv_color_t kText       = lv_color_hex(0xFFFFFF);
const lv_color_t kMuted      = lv_color_hex(0x9AA7B4);
const lv_color_t kWarning    = lv_color_hex(0xFFB000);

lv_obj_t *s_air      = nullptr;
lv_obj_t *s_skin     = nullptr;
lv_obj_t *s_humidity = nullptr;
lv_obj_t *s_link     = nullptr;
lv_obj_t *s_touch    = nullptr;
lv_obj_t *s_clock    = nullptr;

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text)
{
  lv_obj_t *obj = lv_label_create(parent);
  lv_obj_set_style_text_font(obj, font, 0);
  lv_obj_set_style_text_color(obj, color, 0);
  lv_label_set_text(obj, text);
  return obj;
}

// One measurement: a caption and, under it, the value. Returns the value label.
lv_obj_t *measurement(lv_obj_t *parent, const char *caption, lv_coord_t x)
{
  lv_obj_t *title = label(parent, &lv_font_montserrat_24, kMuted, caption);
  lv_obj_align(title, LV_ALIGN_TOP_MID, x, 120);
  lv_obj_t *value = label(parent, &lv_font_montserrat_48, kText, "--");
  lv_obj_align(value, LV_ALIGN_TOP_MID, x, 170);
  return value;
}

void setText(lv_obj_t *obj, const char *text)
{
  // LVGL redraws a label even when the text is the same.
  if (strcmp(lv_label_get_text(obj), text) != 0) {
    lv_label_set_text(obj, text);
  }
}

void refresh(lv_timer_t *)
{
  const BoardLinkStatus link = Communication_Status();
  const bool show            = link.alive && link.tel_known;
  char text[96];

  // "--" whenever there is no measurement: never a number that is not one.
  if (show && link.tel.air_valid) {
    snprintf(text, sizeof(text), "%.1f °C", link.tel.air_c);
  } else {
    snprintf(text, sizeof(text), "--");
  }
  setText(s_air, text);

  if (show && link.tel.skin_valid) {
    snprintf(text, sizeof(text), "%.1f °C", link.tel.skin_c);
  } else {
    snprintf(text, sizeof(text), "--");
  }
  setText(s_skin, text);

  if (show && link.tel.humidity_valid) {
    snprintf(text, sizeof(text), "%.0f %%", link.tel.humidity_pct);
  } else {
    snprintf(text, sizeof(text), "--");
  }
  setText(s_humidity, text);

  if (!link.alive) {
    snprintf(text, sizeof(text), "No link with the board");
  } else if (!link.state_known) {
    snprintf(text, sizeof(text), "Board heard, waiting for its state");
  } else {
    snprintf(text, sizeof(text), "Board V%d%c  firmware %s  serial %d", link.state.hwNum,
             link.state.hwRev, link.state.fwVer, link.state.serialNumber);
  }
  setText(s_link, text);
  lv_obj_set_style_text_color(s_link, link.alive ? kMuted : kWarning, 0);

  // The time is the one of the board, never the one of the RTC of this board.
  if (link.clock.board_epoch != 0) {
    const time_t t = static_cast<time_t>(link.clock.board_epoch);
    struct tm utc  = {};
    gmtime_r(&t, &utc);
    snprintf(text, sizeof(text), "%04d-%02d-%02d %02d:%02d:%02d UTC", utc.tm_year + 1900,
             utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec);
  } else {
    snprintf(text, sizeof(text), "No date");
  }
  setText(s_clock, text);

  const Gt911Stats touch = gt911Stats();
  snprintf(text, sizeof(text), "Touch: %u presses, last at %u, %u",
           static_cast<unsigned>(touch.press_events), static_cast<unsigned>(touch.last_x),
           static_cast<unsigned>(touch.last_y));
  setText(s_touch, text);
}

} // namespace

void MainScreen_Create(void)
{
  lv_obj_t *screen = lv_obj_create(nullptr);
  lv_obj_set_style_bg_color(screen, kBackground, 0);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
  lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *title = label(screen, &lv_font_montserrat_28, kText, "IncuNest-DC");
  lv_obj_align(title, LV_ALIGN_TOP_LEFT, 24, 20);

  char version[96];
  snprintf(version, sizeof(version), "Display firmware DC-%s  (stage E1.1, provisional screen)",
           esp_app_get_description()->version);
  lv_obj_t *sub = label(screen, &lv_font_montserrat_16, kMuted, version);
  lv_obj_align(sub, LV_ALIGN_TOP_LEFT, 24, 60);

  s_clock = label(screen, &lv_font_montserrat_20, kMuted, "");
  lv_obj_align(s_clock, LV_ALIGN_TOP_RIGHT, -24, 26);

  s_air      = measurement(screen, "Air", -250);
  s_skin     = measurement(screen, "Skin", 0);
  s_humidity = measurement(screen, "Humidity", 250);

  lv_obj_t *note =
      label(screen, &lv_font_montserrat_16, kMuted, "Skin temperature is not calibrated in this stage.");
  lv_obj_align(note, LV_ALIGN_TOP_MID, 0, 260);

  s_link = label(screen, &lv_font_montserrat_20, kMuted, "");
  lv_obj_align(s_link, LV_ALIGN_BOTTOM_LEFT, 24, -56);
  s_touch = label(screen, &lv_font_montserrat_16, kMuted, "");
  lv_obj_align(s_touch, LV_ALIGN_BOTTOM_LEFT, 24, -24);

  lv_timer_create(refresh, kRefreshMs, nullptr);
  refresh(nullptr);
  lv_scr_load(screen);
}
