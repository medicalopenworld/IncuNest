#include "ui/menu_dialog.h"

#include <cstdint>

#include "lvgl.h"

#include "ui/baby_screen.h"
#include "ui/settings_dialog.h"
#include "ui/theme.h"
#include "ui/time_dialog.h"
#include "ui/ui_root.h"
#include "ui/ui_text.h"

namespace {

// Card and options of the current display (MenuDialog.cpp).
constexpr int kCardW = 780, kCardH = 460;
constexpr int kOptW = 178, kOptH = 318, kOptGap = 16;

lv_obj_t *s_overlay = nullptr;
lv_obj_t *s_title   = nullptr;
lv_obj_t *s_opt_title[4] = {};
lv_obj_t *s_opt_symbol[4] = {};

void close_cb(lv_event_t *e)
{
  // A touch on the card itself does not close: only the veil or the X.
  if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
    MenuDialog_Close();
  }
}

void time_cb(lv_event_t *)
{
  MenuDialog_Close();
  TimeDialog_Open();
}

void babies_cb(lv_event_t *)
{
  MenuDialog_Close();
  BabyScreen_Open();
}

void settings_cb(lv_event_t *)
{
  MenuDialog_Close();
  SettingsDialog_Open();
}

void make_option(lv_obj_t *parent, int idx, const char *symbol, bool enabled, lv_event_cb_t cb)
{
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_size(btn, kOptW, kOptH);
  lv_obj_align(btn, LV_ALIGN_TOP_LEFT, idx * (kOptW + kOptGap), 56);
  lv_obj_set_style_radius(btn, 10, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_color(btn, enabled ? theme::headingButton() : lv_color_hex(0xB0B0B0),
                            LV_PART_MAIN);
  if (enabled) {
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, nullptr);
  } else {
    lv_obj_clear_flag(btn, LV_OBJ_FLAG_CLICKABLE);
  }
  lv_obj_t *sym = lv_label_create(btn);
  lv_label_set_text(sym, symbol);
  lv_obj_set_style_text_font(sym, &lv_font_montserrat_48, LV_PART_MAIN);
  lv_obj_set_style_text_color(sym, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_align(sym, LV_ALIGN_CENTER, 0, -40);
  s_opt_symbol[idx] = sym;
  lv_obj_t *t = lv_label_create(btn);
  lv_obj_set_width(t, kOptW - 16);
  lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_set_style_text_font(t, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_obj_set_style_text_color(t, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_label_set_text(t, "");
  lv_obj_align(t, LV_ALIGN_CENTER, 0, 50);
  s_opt_title[idx] = t;
}

void refresh_texts()
{
  uiSetText(s_title, UiRoot_Text(STR_MENU_UC));
  uiSetText(s_opt_title[0], UiRoot_Text(STR_MENU_TIME));
  uiSetText(s_opt_title[1], UiRoot_Text(STR_MENU_BABIES));
  uiSetText(s_opt_title[2], UiRoot_Text(STR_SETTINGS));
  uiSetText(s_opt_title[3], UiRoot_Text(STR_HELP_UC));
}

} // namespace

void MenuDialog_Create(lv_obj_t *screen)
{
  s_overlay = lv_obj_create(screen);
  lv_obj_remove_style_all(s_overlay);
  lv_obj_set_size(s_overlay, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(s_overlay, lv_color_hex(0x000000), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_overlay, LV_OPA_70, LV_PART_MAIN);
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(s_overlay, close_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);

  lv_obj_t *card = lv_obj_create(s_overlay);
  lv_obj_set_size(card, kCardW, kCardH);
  lv_obj_center(card);
  lv_obj_set_style_radius(card, 12, LV_PART_MAIN);
  lv_obj_set_style_border_width(card, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_all(card, 0, LV_PART_MAIN);
  lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t *content = lv_obj_create(card);
  lv_obj_remove_style_all(content);
  lv_obj_set_size(content, kCardW - 20, kCardH - 20);
  lv_obj_center(content);
  lv_obj_clear_flag(content, LV_OBJ_FLAG_SCROLLABLE);

  s_title = lv_label_create(content);
  lv_obj_set_style_text_font(s_title, &lv_font_montserrat_28, LV_PART_MAIN);
  lv_label_set_text(s_title, "");
  lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 6);

  lv_obj_t *x = lv_btn_create(content);
  lv_obj_set_size(x, 44, 44);
  lv_obj_align(x, LV_ALIGN_TOP_RIGHT, 0, 0);
  lv_obj_set_style_radius(x, 8, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(x, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_color(x, lv_color_hex(0xAA3333), LV_PART_MAIN);
  lv_obj_add_event_cb(x, [](lv_event_t *) { MenuDialog_Close(); }, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *xl = lv_label_create(x);
  lv_label_set_text(xl, LV_SYMBOL_CLOSE);
  lv_obj_set_style_text_color(xl, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_center(xl);

  make_option(content, 0, "--:--", true, time_cb);
  make_option(content, 1, LV_SYMBOL_LIST, true, babies_cb);
  make_option(content, 2, LV_SYMBOL_SETTINGS, true, settings_cb);
  make_option(content, 3, "?", false, nullptr);
}

void MenuDialog_Open(void)
{
  refresh_texts();
  lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_overlay);
}

void MenuDialog_Close(void)
{
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
}

bool MenuDialog_IsOpen(void)
{
  return s_overlay != nullptr && !lv_obj_has_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
}

void MenuDialog_Refresh(const UiFrame &frame)
{
  if (!MenuDialog_IsOpen()) {
    return;
  }
  // Left open and forgotten, it closes by itself.
  if (lv_disp_get_inactive_time(nullptr) >= kMenuIdleMs) {
    MenuDialog_Close();
    return;
  }
  refresh_texts();
  // The symbol of DATE AND TIME is the time itself, as in the heading.
  char time_text[32], date_text[40];
  if (!uiClockText(frame.snap->clock, time_text, sizeof(time_text), date_text, sizeof(date_text))) {
    snprintf(time_text, sizeof(time_text), "--:--");
  }
  uiSetText(s_opt_symbol[0], time_text);
}
