#include "ui/confirm_off.h"

#include <cstdio>

#include "lvgl.h"

#include "ui/alarm_layer.h"
#include "ui/theme.h"

namespace {

lv_obj_t *s_overlay      = nullptr;
lv_obj_t *s_title        = nullptr;
lv_obj_t *s_cancel_label = nullptr;
lv_obj_t *s_off_label    = nullptr;
DispIntentKind s_what    = DispIntentKind::TemperatureOff;

void hide_dialog()
{
  uiSetHidden(s_overlay, true);
}

void cancel_cb(lv_event_t *e)
{
  // A touch on the card itself is not a cancel: only the overlay around it.
  if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
    hide_dialog();
  }
}

void off_cb(lv_event_t *)
{
  hide_dialog();
  DispIntent intent = {};
  intent.kind       = s_what;
  UiRoot_Submit(intent);
}

void refresh_texts()
{
  const ui_str_id_t subject =
      (s_what == DispIntentKind::PhototherapyOff) ? STR_PHOTOTHERAPY : STR_TEMPERATURE;
  char title[64];
  snprintf(title, sizeof(title), "%s %s?", UiRoot_Text(STR_TURN_OFF), UiRoot_Text(subject));
  uiSetText(s_title, title);
  uiSetText(s_cancel_label, UiRoot_Text(STR_CANCEL_UC));
  uiSetText(s_off_label, UiRoot_Text(STR_TURN_OFF));
}

lv_obj_t *make_button(lv_obj_t *parent, lv_color_t color, lv_obj_t **label)
{
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_size(btn, 170, 64);
  lv_obj_set_style_radius(btn, 8, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_color(btn, color, LV_PART_MAIN);
  *label = lv_label_create(btn);
  lv_obj_set_style_text_font(*label, &lv_font_montserrat_18, LV_PART_MAIN);
  lv_obj_set_style_text_color(*label, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_label_set_text(*label, "");
  lv_obj_center(*label);
  return btn;
}

} // namespace

void ConfirmOff_Create(lv_obj_t *screen)
{
  // Transparent overlay over the whole screen: it takes the touches meant for
  // the controls below while the question is open, but hides nothing, so the
  // air temperature stays in view (IEC 60601-2-19 201.12.1.105).
  s_overlay = lv_obj_create(screen);
  lv_obj_remove_style_all(s_overlay);
  lv_obj_set_size(s_overlay, lv_pct(100), lv_pct(100));
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(s_overlay, cancel_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);

  // The card on the right column (phototherapy and humidity), never over the
  // temperature panel.
  lv_obj_t *card = lv_obj_create(s_overlay);
  lv_obj_set_size(card, 384, 220);
  lv_obj_align(card, LV_ALIGN_CENTER, 195, 10);
  lv_obj_set_style_radius(card, 12, LV_PART_MAIN);
  lv_obj_set_style_border_width(card, 3, LV_PART_MAIN);
  lv_obj_set_style_border_color(card, theme::toggleTurnOff(), LV_PART_MAIN);
  lv_obj_set_style_bg_color(card, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  // Clickable so that a touch on the card does not reach the overlay.
  lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);

  lv_obj_t *icon = lv_label_create(card);
  lv_label_set_text(icon, LV_SYMBOL_WARNING);
  lv_obj_set_style_text_font(icon, &lv_font_montserrat_28, LV_PART_MAIN);
  lv_obj_set_style_text_color(icon, theme::toggleTurnOff(), LV_PART_MAIN);
  lv_obj_align(icon, LV_ALIGN_TOP_MID, 0, 0);

  s_title = lv_label_create(card);
  lv_obj_set_width(s_title, 340);
  lv_label_set_long_mode(s_title, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_set_style_text_font(s_title, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_label_set_text(s_title, "");
  lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 40);

  // CANCEL on the left, as the safe choice; TURN OFF on the right in the red
  // of the toggle that switches a control off.
  lv_obj_t *cancel = make_button(card, theme::headingButton(), &s_cancel_label);
  lv_obj_align(cancel, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  lv_obj_add_event_cb(cancel, [](lv_event_t *) { hide_dialog(); }, LV_EVENT_CLICKED, nullptr);

  lv_obj_t *off = make_button(card, theme::toggleTurnOff(), &s_off_label);
  lv_obj_align(off, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  lv_obj_add_event_cb(off, off_cb, LV_EVENT_CLICKED, nullptr);
}

void ConfirmOff_Show(DispIntentKind what)
{
  if (what != DispIntentKind::TemperatureOff && what != DispIntentKind::PhototherapyOff) {
    return;
  }
  s_what = what;
  refresh_texts();
  // The alarm list is on the top layer and would cover the card.
  AlarmLayer_CloseList();
  uiSetHidden(s_overlay, false);
  lv_obj_move_foreground(s_overlay);
}

void ConfirmOff_Hide(void)
{
  hide_dialog();
}

void ConfirmOff_Refresh(const UiFrame &)
{
  if (!lv_obj_has_flag(s_overlay, LV_OBJ_FLAG_HIDDEN)) {
    refresh_texts(); // the board may change the language meanwhile
  }
}
