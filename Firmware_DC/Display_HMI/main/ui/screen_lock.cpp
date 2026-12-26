#include "ui/screen_lock.h"

#include <cmath>
#include <cstdio>

#include "disp_profile.h"
#include "disp_settings.h"
#include "disp_vitals.h"
#include "disp_wizard.h"
#include "protocol/CommTask.h"
#include "ui/alarm_layer.h"
#include "ui/baby_identity.h"
#include "ui/theme.h"
#include "ui/ui_text.h"

LV_IMG_DECLARE(ui_img_windvector_png); // wind, white: air
LV_IMG_DECLARE(ui_img_bebe_icon_png);  // baby: skin
LV_IMG_DECLARE(ui_img_302897630);      // drop, white: humidity
LV_IMG_DECLARE(ui_img_flecha_png);     // arrow from measurement to set point
LV_IMG_DECLARE(ui_img_check_png);      // status: no alarm
LV_IMG_DECLARE(ui_img_candado_png);    // padlock of the prompt

LV_FONT_DECLARE(ui_font_vitals_value); // 48 px, PR and SpO2
LV_FONT_DECLARE(ui_font_vitals_small); // 20 px, PI
LV_FONT_DECLARE(ui_font_vitals_title); // 16 px, titles
LV_FONT_DECLARE(ui_font_vitals_unit);  // 14 px, units

namespace {

// Colours of the current lock screen.
inline lv_color_t bg() { return lv_color_hex(0x242323); }
inline lv_color_t white() { return lv_color_hex(0xFFFFFF); }
inline lv_color_t dateGrey() { return lv_color_hex(0x888888); }
inline lv_color_t frameGrey() { return lv_color_hex(0x6A6A6A); }
inline lv_color_t barTrack() { return lv_color_hex(0x404040); }
inline lv_color_t photoGreen() { return lv_color_hex(0x00FF00); }
inline lv_color_t progress() { return lv_color_hex(0x4EC7FF); }
constexpr uint32_t kPrColor   = 0x5CD08A;
constexpr uint32_t kSpo2Color = 0x3CC8E0; // also the waveform
constexpr uint32_t kPiColor   = 0xB9A6F5;

// Waveform: 25 mm/s on a panel of 800 px / 154 mm, 649 px wide: 250 points
// at 50 Hz, 5 s (LOCK_PPG_* of the current ElementsCreation.h). The gap of
// 0.24 s ahead of the cursor breaks the line between the newest sample and
// the oldest one and shows where the sweep is.
constexpr int kPpgWidthPx = 649;
constexpr int kPpgPoints  = 250;
constexpr int kPpgGap     = 12;
constexpr int kVitWidthPx = 780 - kPpgWidthPx - 9;

// Prompt: box x 190..610, y 90..390; progress bars 10 px thick.
constexpr int kPromptW   = 420;
constexpr int kPromptH   = 300;
constexpr int kBarThick  = 10;

lv_obj_t *s_screen;
lv_obj_t *s_mark; // "DC" and the two versions, top left
lv_obj_t *s_time, *s_date;
lv_obj_t *s_air_title, *s_air_value;
lv_obj_t *s_skin_title, *s_skin_value;
lv_obj_t *s_patient_name, *s_patient_detail;
lv_obj_t *s_hum_title, *s_hum_value, *s_hum_icon;
// Set point rows: [0] air, [1] skin, [2] humidity.
lv_obj_t *s_target[3];
lv_obj_t *s_target_title[3];
lv_obj_t *s_target_value[3];
lv_obj_t *s_target_bar[2];
lv_obj_t *s_status_title;
lv_obj_t *s_check;
lv_obj_t *s_alarm_btn;
lv_obj_t *s_alarm_count;
lv_obj_t *s_photo;
lv_obj_t *s_photo_title;
lv_obj_t *s_photo_value;
lv_obj_t *s_prompt;
lv_obj_t *s_prompt_text;
lv_obj_t *s_prompt_bar[4]; // top, right, bottom, left
lv_obj_t *s_ppg_frame;
lv_obj_t *s_ppg_chart;
lv_chart_series_t *s_ppg_series;
lv_obj_t *s_vit_cont;
lv_obj_t *s_vit_pr, *s_vit_spo2, *s_vit_pi;
bool s_ppg_shown;
// The board sends 50 samples a second. A trace that stops moving while the
// probe still reads "on the baby" (the SpO2 path of the board silent, the
// link kept alive by CTRL,STATE) would look like a current pleth: after
// kPpgStaleMs with no sample it is blanked until samples come again.
constexpr uint32_t kPpgStaleMs = 1000;
uint32_t s_ppg_last_ms;
bool s_ppg_blank;

// --- Building ---------------------------------------------------------------

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color)
{
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, LV_PART_MAIN);
  lv_obj_set_style_text_color(l, color, LV_PART_MAIN);
  lv_label_set_text(l, "");
  return l;
}

// Left edge at x, vertical centre at cy (screen pixels).
lv_obj_t *label_at(lv_obj_t *parent, int x, int cy, const lv_font_t *font, lv_color_t color)
{
  lv_obj_t *l = label(parent, font, color);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, x, cy - 240);
  return l;
}

// Centre at (cx, cy) (screen pixels).
lv_obj_t *image_at(lv_obj_t *parent, const void *src, int cx, int cy, uint16_t zoom = 256)
{
  lv_obj_t *img = lv_img_create(parent);
  lv_img_set_src(img, src);
  if (zoom != 256) {
    lv_img_set_zoom(img, zoom);
  }
  lv_obj_align(img, LV_ALIGN_CENTER, cx - 400, cy - 240);
  lv_obj_add_flag(img, LV_OBJ_FLAG_EVENT_BUBBLE);
  return img;
}

// A transparent box on the screen that lets touches through to it.
lv_obj_t *group(int x, int y, int w, int h)
{
  lv_obj_t *g = lv_obj_create(s_screen);
  lv_obj_remove_style_all(g);
  lv_obj_set_size(g, w, h);
  lv_obj_set_pos(g, x, y);
  lv_obj_clear_flag(g, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(g, LV_OBJ_FLAG_EVENT_BUBBLE);
  return g;
}

void screen_pressed_cb(lv_event_t *e)
{
  // Only touches on the screen itself or bubbled from its plain children: the
  // prompt and the alarm button take their own.
  (void)e;
  UiRoot_LockTouch();
}

void prompt_cb(lv_event_t *e)
{
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED) {
    UiRoot_HoldStart();
  } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    UiRoot_HoldEnd();
  }
}

void alarm_btn_cb(lv_event_t *)
{
  AlarmLayer_OpenList();
}

void create_heading()
{
  s_time = label(s_screen, &lv_font_montserrat_26, white());
  lv_obj_align(s_time, LV_ALIGN_CENTER, 173 - 400, 18 - 240);
  s_date = label(s_screen, &lv_font_montserrat_14, dateGrey());
  lv_obj_align(s_date, LV_ALIGN_CENTER, 173 - 400, 40 - 240);

  // The baby in charge (stage D5), where the current display has it.
  s_patient_name = label(s_screen, &lv_font_montserrat_20, white());
  lv_obj_set_width(s_patient_name, 340);
  lv_label_set_long_mode(s_patient_name, LV_LABEL_LONG_DOT);
  lv_obj_set_pos(s_patient_name, 350, 6);
  lv_obj_add_flag(s_patient_name, LV_OBJ_FLAG_HIDDEN);
  s_patient_detail = label(s_screen, &lv_font_montserrat_14, lv_color_hex(0xBBBBBB));
  lv_obj_set_width(s_patient_detail, 340);
  lv_label_set_long_mode(s_patient_detail, LV_LABEL_LONG_CLIP);
  lv_obj_set_pos(s_patient_detail, 350, 32);
  lv_obj_add_flag(s_patient_detail, LV_OBJ_FLAG_HIDDEN);
}

void create_readings()
{
  s_air_title  = label_at(s_screen, 30, 90, &lv_font_montserrat_18, white());
  image_at(s_screen, &ui_img_windvector_png, 65, 145);
  s_air_value  = label_at(s_screen, 130, 145, &lv_font_montserrat_48, white());
  s_skin_title = label_at(s_screen, 30, 181, &lv_font_montserrat_18, white());
  image_at(s_screen, &ui_img_bebe_icon_png, 65, 235);
  s_skin_value = label_at(s_screen, 130, 235, &lv_font_montserrat_48, white());
  s_hum_title  = label_at(s_screen, 30, 270, &lv_font_montserrat_18, white());
  s_hum_icon   = image_at(s_screen, &ui_img_302897630, 55, 325);
  s_hum_value  = label_at(s_screen, 130, 325, &lv_font_montserrat_48, white());

  // Set point rows, beside the reading they rule: an arrow, the title above,
  // the value, and for the temperature the heater power that the board
  // applies (CTRL,DUTY), 16 x 48, as the current one.
  static const int kRowCy[3] = {145, 235, 325};
  for (int i = 0; i < 3; i++) {
    const int cy        = kRowCy[i];
    s_target[i]         = group(280, cy - 65, 270, 110);
    lv_obj_t *arrow     = image_at(s_target[i], &ui_img_flecha_png, 310, cy, 100);
    // Scaled from its left edge: LVGL scales about the pivot (the centre by
    // default) and keeps the box of the full image, so the 39 % arrow sat in
    // the middle of a 134 px box, over the value (bench, 2026-12-15).
    lv_img_set_pivot(arrow, 0, ui_img_flecha_png.header.h / 2);
    lv_obj_align(arrow, LV_ALIGN_LEFT_MID, 10, 10); // inside the group
    s_target_title[i] = label(s_target[i], &lv_font_montserrat_18, white());
    lv_obj_align(s_target_title[i], LV_ALIGN_TOP_LEFT, 70, 8);
    s_target_value[i] = label(s_target[i], &lv_font_montserrat_48, white());
    lv_obj_align(s_target_value[i], LV_ALIGN_LEFT_MID, i == 2 ? 95 : 70, 10);
    if (i < 2) {
      lv_obj_t *bar = lv_bar_create(s_target[i]);
      lv_bar_set_range(bar, 0, theme::kPowerBarMax);
      lv_bar_set_value(bar, 0, LV_ANIM_OFF);
      lv_obj_set_size(bar, theme::kPowerBarWidth, theme::kPowerBarHeight);
      lv_obj_align(bar, LV_ALIGN_LEFT_MID, 235, 10);
      lv_obj_set_style_bg_color(bar, barTrack(), LV_PART_MAIN);
      lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_MAIN);
      lv_obj_set_style_bg_color(bar, theme::powerBar(), LV_PART_INDICATOR);
      lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
      lv_obj_add_flag(bar, LV_OBJ_FLAG_EVENT_BUBBLE);
      lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE);
      s_target_bar[i] = bar;
    }
    lv_obj_add_flag(s_target[i], LV_OBJ_FLAG_HIDDEN);
  }
}

void create_status()
{
  s_status_title = label_at(s_screen, 565, 120, &lv_font_montserrat_20, white());
  s_check        = image_at(s_screen, &ui_img_check_png, 750, 120, 200);
  lv_obj_add_flag(s_check, LV_OBJ_FLAG_HIDDEN);

  // The alarm button of the main screen, blue square with the bell and the
  // count in a red badge: a touch opens the alarm list.
  s_alarm_btn = lv_btn_create(s_screen);
  lv_obj_set_size(s_alarm_btn, 64, 64);
  lv_obj_align(s_alarm_btn, LV_ALIGN_CENTER, 750 - 400, 120 - 240);
  lv_obj_set_style_radius(s_alarm_btn, 8, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_alarm_btn, theme::headingButton(), LV_PART_MAIN);
  lv_obj_set_style_shadow_width(s_alarm_btn, 0, LV_PART_MAIN);
  lv_obj_set_ext_click_area(s_alarm_btn, 18);
  lv_obj_add_event_cb(s_alarm_btn, alarm_btn_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *bell = label(s_alarm_btn, &lv_font_montserrat_28, white());
  lv_label_set_text(bell, LV_SYMBOL_BELL);
  lv_obj_center(bell);
  lv_obj_t *badge = lv_obj_create(s_alarm_btn);
  lv_obj_remove_style_all(badge);
  lv_obj_set_size(badge, 26, 26);
  lv_obj_align(badge, LV_ALIGN_TOP_RIGHT, 10, -10);
  lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(badge, theme::badgeAlarm(), LV_PART_MAIN);
  lv_obj_set_style_border_color(badge, white(), LV_PART_MAIN);
  lv_obj_set_style_border_width(badge, 2, LV_PART_MAIN);
  lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(badge, LV_OBJ_FLAG_EVENT_BUBBLE);
  s_alarm_count = label(badge, &lv_font_montserrat_14, white());
  lv_obj_center(s_alarm_count);
  lv_obj_add_flag(s_alarm_btn, LV_OBJ_FLAG_HIDDEN);

  // Phototherapy countdown, green, as the current one.
  s_photo       = group(465, 150, 350, 60);
  s_photo_title = label(s_photo, &lv_font_montserrat_20, white());
  lv_obj_align(s_photo_title, LV_ALIGN_LEFT_MID, 0, 0);
  s_photo_value = label(s_photo, &lv_font_montserrat_26, photoGreen());
  lv_obj_align(s_photo_value, LV_ALIGN_RIGHT_MID, -30, 0);
  lv_obj_add_flag(s_photo, LV_OBJ_FLAG_HIDDEN);
}

void create_pulse_ox()
{
  // Frame around chart and readings, x 4..796, y 362..479.
  s_ppg_frame = group(4, 362, 792, 117);
  lv_obj_set_style_border_color(s_ppg_frame, frameGrey(), LV_PART_MAIN);
  lv_obj_set_style_border_width(s_ppg_frame, 2, LV_PART_MAIN);
  lv_obj_set_style_border_opa(s_ppg_frame, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(s_ppg_frame, 8, LV_PART_MAIN);
  lv_obj_add_flag(s_ppg_frame, LV_OBJ_FLAG_HIDDEN);

  // CIRCULAR, not SHIFT: in SHIFT mode LVGL invalidates the whole chart at
  // every sample; in CIRCULAR only the strips around the cursor.
  s_ppg_chart = lv_chart_create(s_screen);
  lv_obj_set_size(s_ppg_chart, kPpgWidthPx, 105);
  lv_obj_set_pos(s_ppg_chart, 10, 368);
  lv_obj_clear_flag(s_ppg_chart, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(s_ppg_chart, LV_OBJ_FLAG_EVENT_BUBBLE);
  lv_chart_set_type(s_ppg_chart, LV_CHART_TYPE_LINE);
  lv_chart_set_point_count(s_ppg_chart, kPpgPoints);
  lv_chart_set_update_mode(s_ppg_chart, LV_CHART_UPDATE_MODE_CIRCULAR);
  lv_chart_set_range(s_ppg_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 255);
  lv_chart_set_div_line_count(s_ppg_chart, 0, 0);
  lv_obj_set_style_bg_color(s_ppg_chart, bg(), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_ppg_chart, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_border_width(s_ppg_chart, 0, LV_PART_MAIN);
  lv_obj_set_style_radius(s_ppg_chart, 2, LV_PART_MAIN);
  lv_obj_set_style_pad_all(s_ppg_chart, 0, LV_PART_MAIN);
  lv_obj_set_style_size(s_ppg_chart, 0, LV_PART_INDICATOR);
  // Cyan as the SpO2 value: pleth and SpO2 come from the same sensor.
  lv_obj_set_style_line_color(s_ppg_chart, lv_color_hex(kSpo2Color), LV_PART_ITEMS);
  lv_obj_set_style_line_width(s_ppg_chart, 2, LV_PART_ITEMS);
  s_ppg_series = lv_chart_add_series(s_ppg_chart, lv_color_hex(kSpo2Color), LV_CHART_AXIS_PRIMARY_Y);
  lv_chart_set_all_value(s_ppg_chart, s_ppg_series, LV_CHART_POINT_NONE);
  lv_obj_add_flag(s_ppg_chart, LV_OBJ_FLAG_HIDDEN);

  // Readings: three rows, title left and value right in the same colour.
  s_vit_cont = group(800 - 10 - kVitWidthPx, 368, kVitWidthPx, 105);
  lv_obj_add_flag(s_vit_cont, LV_OBJ_FLAG_HIDDEN);
  struct Row {
    const char *title;
    const char *unit;
    uint32_t color;
    const lv_font_t *font;
    bool title_centred;
    lv_obj_t **value;
  };
  const Row rows[] = {
      {"PR", "bpm", kPrColor, &ui_font_vitals_value, true, &s_vit_pr},
      {"SpO2", "%", kSpo2Color, &ui_font_vitals_value, true, &s_vit_spo2},
      {"PI %", nullptr, kPiColor, &ui_font_vitals_small, false, &s_vit_pi},
  };
  // The line box of these fonts is the ink box of their glyphs: 3 px clear of
  // the frame above and below, what is left shared between the two gaps.
  const lv_coord_t panel_h = 105, margin = 3;
  lv_coord_t digits_h = 0;
  for (const Row &r : rows) {
    digits_h += r.font->line_height;
  }
  const lv_coord_t row_gap = (panel_h - 2 * margin - digits_h) / 2;
  lv_coord_t row_y         = margin;
  const lv_coord_t title_asc = ui_font_vitals_title.line_height - ui_font_vitals_title.base_line;
  const lv_coord_t unit_gap  = ui_font_vitals_title.base_line + 2;
  const lv_coord_t unit_asc  = ui_font_vitals_unit.line_height - ui_font_vitals_unit.base_line;
  for (const Row &r : rows) {
    *r.value = label(s_vit_cont, r.font, lv_color_hex(r.color));
    lv_label_set_text(*r.value, "--");
    lv_obj_align(*r.value, LV_ALIGN_TOP_RIGHT, 0, row_y);
    const lv_coord_t digits_asc = r.font->line_height - r.font->base_line;
    const lv_coord_t block_asc  = title_asc + (r.unit ? unit_gap + unit_asc : 0);
    const lv_coord_t title_y =
        row_y + (r.title_centred ? (digits_asc - block_asc) / 2 : digits_asc - block_asc);
    lv_obj_t *title = label(s_vit_cont, &ui_font_vitals_title, lv_color_hex(r.color));
    lv_label_set_text(title, r.title);
    lv_obj_align(title, LV_ALIGN_TOP_LEFT, 0, title_y);
    if (r.unit) {
      lv_obj_t *unit = label(s_vit_cont, &ui_font_vitals_unit, lv_color_hex(r.color));
      lv_label_set_text(unit, r.unit);
      lv_obj_align(unit, LV_ALIGN_TOP_LEFT, 0, title_y + title_asc + unit_gap);
    }
    row_y += r.font->line_height + row_gap;
  }
}

void create_prompt()
{
  s_prompt = lv_obj_create(s_screen);
  lv_obj_remove_style_all(s_prompt);
  lv_obj_set_size(s_prompt, kPromptW, kPromptH);
  lv_obj_center(s_prompt);
  lv_obj_set_style_bg_color(s_prompt, lv_color_hex(0x000000), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_prompt, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_border_color(s_prompt, white(), LV_PART_MAIN);
  lv_obj_set_style_border_width(s_prompt, 2, LV_PART_MAIN);
  lv_obj_set_style_radius(s_prompt, 12, LV_PART_MAIN);
  lv_obj_set_style_clip_corner(s_prompt, true, LV_PART_MAIN);
  lv_obj_add_flag(s_prompt, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s_prompt, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(s_prompt, prompt_cb, LV_EVENT_ALL, nullptr);

  s_prompt_text = label(s_prompt, &lv_font_montserrat_26, white());
  lv_obj_set_style_text_align(s_prompt_text, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_align(s_prompt_text, LV_ALIGN_CENTER, 0, -50);
  lv_obj_t *pad = lv_img_create(s_prompt);
  lv_img_set_src(pad, &ui_img_candado_png);
  lv_img_set_zoom(pad, 384);
  lv_obj_set_style_img_recolor(pad, white(), LV_PART_MAIN);
  lv_obj_set_style_img_recolor_opa(pad, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_align(pad, LV_ALIGN_CENTER, 0, 50);
  lv_obj_clear_flag(pad, LV_OBJ_FLAG_CLICKABLE);

  // Progress: four bars filling clockwise from the top left corner.
  for (lv_obj_t *&b : s_prompt_bar) {
    b = lv_obj_create(s_prompt);
    lv_obj_remove_style_all(b);
    lv_obj_set_style_bg_color(b, progress(), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_clear_flag(b, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(b, 0, 0);
  }
  lv_obj_add_flag(s_prompt, LV_OBJ_FLAG_HIDDEN);
}

// Each bar gets a quarter of the hold.
void set_progress(uint32_t permille)
{
  const int w = kPromptW, h = kPromptH, t = kBarThick;
  int q[4];
  for (int i = 0; i < 4; i++) {
    const int part = static_cast<int>(permille) - i * 250;
    q[i]           = part <= 0 ? 0 : (part >= 250 ? 250 : part);
  }
  const int top    = w * q[0] / 250;
  const int right  = h * q[1] / 250;
  const int bottom = w * q[2] / 250;
  const int left   = h * q[3] / 250;
  lv_obj_set_pos(s_prompt_bar[0], 0, 0);
  lv_obj_set_size(s_prompt_bar[0], top, top ? t : 0);
  lv_obj_set_pos(s_prompt_bar[1], w - t, 0);
  lv_obj_set_size(s_prompt_bar[1], right ? t : 0, right);
  lv_obj_set_pos(s_prompt_bar[2], w - bottom, h - t);
  lv_obj_set_size(s_prompt_bar[2], bottom, bottom ? t : 0);
  lv_obj_set_pos(s_prompt_bar[3], 0, h - left);
  lv_obj_set_size(s_prompt_bar[3], left ? t : 0, left);
}

void format_temp(float c, char *text, size_t len)
{
  snprintf(text, len, "%.1f\xC2\xB0" "C", static_cast<double>(c));
}

} // namespace

lv_obj_t *ScreenLock_Create(void)
{
  s_screen = lv_obj_create(nullptr);
  lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_color(s_screen, bg(), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_screen, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_add_event_cb(s_screen, screen_pressed_cb, LV_EVENT_PRESSED, nullptr);
  s_mark = theme::firmwareMark(s_screen, lv_color_hex(0x808080));
  create_heading();
  create_readings();
  create_status();
  create_pulse_ox();
  create_prompt();
  return s_screen;
}

void ScreenLock_Refresh(const UiFrame &frame)
{
  const DispLinkSnapshot &snap = *frame.snap;
  const DispState &st          = snap.state;
  const bool sl                = frame.state_live;
  char text[32];
  theme::firmwareMarkRefresh(s_mark, snap.state_known ? snap.state.fwVersion : nullptr);

  char date[40];
  if (uiClockText(snap.clock, text, sizeof(text), date, sizeof(date))) {
    uiSetText(s_time, text);
    uiSetText(s_date, date);
  } else {
    uiSetText(s_time, "--:--");
    uiSetText(s_date, UiRoot_Text(STR_NO_TIME));
  }

  {
    char name[kDispBabyNameLen], detail[48];
    const uint32_t seq = sl ? dispLiveBaby(st) : 0;
    const bool shown =
        seq != 0 && BabyIdentity_Get(seq, name, sizeof(name), detail, sizeof(detail));
    if (shown) {
      uiSetText(s_patient_name, name);
      uiSetText(s_patient_detail, detail);
    }
    uiSetHidden(s_patient_name, !shown);
    uiSetHidden(s_patient_detail, !shown);
  }

  // Readings, always shown (201.12.1.105); "--" when not current.
  uiSetText(s_air_title, UiRoot_Text(STR_AIR_TEMP_COLON));
  uiSetText(s_skin_title, UiRoot_Text(STR_BABY_TEMP_COLON));
  uiSetText(s_hum_title, UiRoot_Text(STR_HUM_COLON));
  if (frame.tel_live && snap.tel.air_valid) {
    format_temp(snap.tel.air_c, text, sizeof(text));
    uiSetText(s_air_value, text);
  } else {
    uiSetText(s_air_value, theme::kNoData);
  }
  if (frame.tel_live && snap.tel.skin_valid) {
    format_temp(snap.tel.skin_c, text, sizeof(text));
    uiSetText(s_skin_value, text);
  } else {
    uiSetText(s_skin_value, theme::kNoData);
  }
  if (frame.tel_live && snap.tel.hum_valid) {
    snprintf(text, sizeof(text), "%d%%", snap.tel.hum_pct);
    uiSetText(s_hum_value, text);
  } else {
    uiSetText(s_hum_value, theme::kNoData);
  }

  // HUMIDITY CONTROL disabled (stage D6): no humidity reading here either,
  // as the current display; never hidden while the board runs the humidity.
  const bool hum_shown =
      dispHumidityPanelVisible(frame.humidity_enabled, snap.state_known, uiHumOn(st));
  uiSetHidden(s_hum_title, !hum_shown);
  uiSetHidden(s_hum_value, !hum_shown);
  uiSetHidden(s_hum_icon, !hum_shown);

  // Set points: the row of the mode that rules, only with its control on.
  // Shown while the last state says so, also with the link lost (values
  // "--"), as the boxes of the main screen.
  const bool known    = snap.state_seen;
  const bool t_on     = known && uiTempOn(st);
  const bool air_mode = st.controlMode == kUiModeAir;
  const bool rows_on[3] = {t_on && air_mode, t_on && !air_mode, known && uiHumOn(st)};
  for (int i = 0; i < 3; i++) {
    uiSetHidden(s_target[i], !rows_on[i]);
    uiSetText(s_target_title[i], UiRoot_Text(i == 2 ? STR_TARGET_HUM : STR_TARGET_TEMP));
  }
  if (sl) {
    format_temp(st.airSetpoint, text, sizeof(text));
    uiSetText(s_target_value[0], text);
    format_temp(st.skinSetpoint, text, sizeof(text));
    uiSetText(s_target_value[1], text);
    snprintf(text, sizeof(text), "%d%%", static_cast<int>(std::lround(st.humiditySetpoint)));
    uiSetText(s_target_value[2], text);
  } else {
    for (lv_obj_t *v : s_target_value) {
      uiSetText(v, theme::kNoData);
    }
  }
  const int duty = (frame.duty_live && t_on) ? snap.duty.heater : 0;
  for (lv_obj_t *bar : s_target_bar) {
    uiSetBarValue(bar, duty);
  }

  // Status: the alarm button with the count, the check with none, nothing
  // when the display does not know (an old check would be a statement about
  // alarms it does not have).
  uiSetText(s_status_title, UiRoot_Text(STR_STATUS_COLON));
  int count = 0;
  if (sl) {
    const uint32_t listed = st.alarmBitmask | st.latchedBitmask;
    for (int id = 1; id < ALARM_COUNT; id++) {
      if (listed & (1u << id)) {
        count++;
      }
    }
  }
  uiSetHidden(s_alarm_btn, !(sl && count > 0));
  uiSetHidden(s_check, !(sl && count == 0));
  if (count > 0) {
    snprintf(text, sizeof(text), "%d", count);
    uiSetText(s_alarm_count, text);
  }

  // Phototherapy countdown (rounded up: "0:00" with the lamp on would read
  // as finished).
  const bool p_on = known && st.phototherapy != 0;
  uiSetHidden(s_photo, !p_on);
  if (p_on) {
    uiSetText(s_photo_title, UiRoot_Text(STR_PHOTO_LOCK));
    if (sl) {
      double left = st.photoTimeRemaining;
      if (!(left > 0.0)) {
        left = 0.0;
      }
      const int minutes = static_cast<int>(std::ceil(left));
      snprintf(text, sizeof(text), "%d:%02d", minutes / 60, minutes % 60);
      uiSetText(s_photo_value, text);
    } else {
      uiSetText(s_photo_value, theme::kNoData);
    }
  }

  // Pulse oximeter.
  DispVitalsText v = {};
  dispVitalsText(snap.alive, snap.probe_known, snap.probe, snap.vit_known, snap.vit_age_ms,
                 snap.vit, &v);
  uiSetHidden(s_vit_cont, !v.show);
  uiSetText(s_vit_pr, v.pr);
  uiSetText(s_vit_spo2, v.spo2);
  uiSetText(s_vit_pi, v.pi);
}

void ScreenLock_ShowPrompt(DispAutolock::Mode mode, uint32_t hold_permille)
{
  const bool open = mode == DispAutolock::Mode::Prompt;
  if (open) {
    uiSetText(s_prompt_text, UiRoot_Text(STR_UNLOCK_HINT));
    if (lv_obj_has_flag(s_prompt, LV_OBJ_FLAG_HIDDEN)) {
      lv_obj_move_foreground(s_prompt);
    }
  }
  uiSetHidden(s_prompt, !open);
  set_progress(open ? hold_permille : 0);
}

void ScreenLock_DrainPpg(bool show)
{
  DispPpgFifo *fifo = Communication_PpgFifo();
  if (!show) {
    fifo->clear();
    if (s_ppg_shown) {
      // From the curve to nothing: cleared, so that a probe applied again
      // does not show a stale trace beside the new one.
      lv_chart_set_all_value(s_ppg_chart, s_ppg_series, LV_CHART_POINT_NONE);
      uiSetHidden(s_ppg_frame, true);
      uiSetHidden(s_ppg_chart, true);
      s_ppg_shown = false;
    }
    return;
  }
  const uint32_t now = UiRoot_NowMs();
  if (!s_ppg_shown) {
    uiSetHidden(s_ppg_frame, false);
    uiSetHidden(s_ppg_chart, false);
    s_ppg_shown   = true;
    s_ppg_last_ms = now;
    s_ppg_blank   = false;
  }
  uint8_t v = 0;
  while (fifo->pop(&v)) {
    s_ppg_last_ms = now;
    s_ppg_blank   = false;
    lv_chart_set_next_value(s_ppg_chart, s_ppg_series, v);
    // Keep the gap blank ahead of the cursor: only the point entering the gap
    // is blanked, the others were in earlier samples. start_point itself, not
    // lv_chart_get_x_start_point(), which returns 0 in CIRCULAR mode (bench,
    // 2026-12-15: a fixed blank near the left edge and no gap ahead). Set by
    // id so that LVGL repaints the point, not only stores it.
    const uint16_t blank = (s_ppg_series->start_point + kPpgGap - 1) % kPpgPoints;
    lv_chart_set_value_by_id(s_ppg_chart, s_ppg_series, blank, LV_CHART_POINT_NONE);
  }
  if (!s_ppg_blank && now - s_ppg_last_ms > kPpgStaleMs) {
    lv_chart_set_all_value(s_ppg_chart, s_ppg_series, LV_CHART_POINT_NONE);
    s_ppg_blank = true;
  }
}
