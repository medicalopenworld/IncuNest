#include "ui/photo_warning.h"

#include <cstdio>

#include "lvgl.h"

#include "disp_command.h" // kDispPhotoMinMinutes, kDispPhotoMaxMinutes
#include "ui/alarm_layer.h"
#include "ui/theme.h"

LV_IMG_DECLARE(ui_img_iso7010_m025_png);

namespace {

lv_obj_t *s_overlay       = nullptr;
lv_obj_t *s_header        = nullptr;
lv_obj_t *s_title         = nullptr;
lv_obj_t *s_body          = nullptr;
lv_obj_t *s_cancel_label  = nullptr;
lv_obj_t *s_turn_on_label = nullptr;
lv_obj_t *s_minutes_label = nullptr;
int *s_minutes            = nullptr;
// Step of - and + (that of the panel of D1).
constexpr int kStepMinutes = 20;

void hide_dialog()
{
  uiSetHidden(s_overlay, true);
}

void overlay_cb(lv_event_t *e)
{
  if (lv_event_get_target(e) == lv_event_get_current_target(e)) {
    hide_dialog();
  }
}

void turn_on_cb(lv_event_t *)
{
  hide_dialog();
  DispIntent intent    = {};
  intent.kind          = DispIntentKind::PhototherapyOn;
  intent.photo_minutes = s_minutes != nullptr ? *s_minutes : kDispPhotoMinMinutes;
  UiRoot_Submit(intent);
}

void refresh_texts()
{
  char header[48];
  snprintf(header, sizeof(header), LV_SYMBOL_WARNING "  %s", UiRoot_Text(STR_PHOTOTHERAPY));
  uiSetText(s_header, header);
  uiSetText(s_title, UiRoot_Text(STR_PHOTO_SAFETY_TITLE));
  uiSetText(s_body, UiRoot_Text(STR_PHOTO_SAFETY_BODY));
  uiSetText(s_cancel_label, UiRoot_Text(STR_CANCEL_UC));
  uiSetText(s_turn_on_label, UiRoot_Text(STR_PHOTO_SAFETY_TURN_ON));
  char minutes[16];
  snprintf(minutes, sizeof(minutes), "%d min", s_minutes != nullptr ? *s_minutes : 0);
  uiSetText(s_minutes_label, minutes);
}

void step_cb(lv_event_t *e)
{
  const int dir = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  if (s_minutes == nullptr) {
    return;
  }
  int m = *s_minutes + dir * kStepMinutes;
  m     = m < kDispPhotoMinMinutes ? kDispPhotoMinMinutes : m;
  m     = m > kDispPhotoMaxMinutes ? kDispPhotoMaxMinutes : m;
  *s_minutes = m;
  refresh_texts();
}

lv_obj_t *make_button(lv_obj_t *parent, lv_color_t color, lv_color_t text, lv_obj_t **label)
{
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_size(btn, 172, 54);
  lv_obj_set_style_radius(btn, 8, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_color(btn, color, LV_PART_MAIN);
  *label = lv_label_create(btn);
  lv_obj_set_style_text_font(*label, &lv_font_montserrat_18, LV_PART_MAIN);
  lv_obj_set_style_text_color(*label, text, LV_PART_MAIN);
  lv_label_set_text(*label, "");
  lv_obj_center(*label);
  return btn;
}

} // namespace

void PhotoWarning_Create(lv_obj_t *screen)
{
  // Transparent overlay: it takes the touches meant for the controls below
  // but hides nothing, so the air temperature stays in view (IEC 60601-2-19
  // 201.12.1.105). The current display dims the whole screen; here the card
  // sits on the right column instead.
  s_overlay = lv_obj_create(screen);
  lv_obj_remove_style_all(s_overlay);
  lv_obj_set_size(s_overlay, lv_pct(100), lv_pct(100));
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(s_overlay, overlay_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);

  // Card, with the colours of the current one (blue border, white).
  lv_obj_t *card = lv_obj_create(s_overlay);
  lv_obj_set_size(card, 384, 408);
  lv_obj_align(card, LV_ALIGN_CENTER, 195, 34);
  lv_obj_set_style_radius(card, 12, LV_PART_MAIN);
  lv_obj_set_style_border_width(card, 3, LV_PART_MAIN);
  lv_obj_set_style_border_color(card, theme::headingButton(), LV_PART_MAIN);
  lv_obj_set_style_bg_color(card, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_set_style_pad_all(card, 0, LV_PART_MAIN);
  lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);

  s_header = lv_label_create(card);
  lv_obj_set_style_text_font(s_header, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_header, theme::headingButton(), LV_PART_MAIN);
  lv_label_set_text(s_header, "");
  lv_obj_set_pos(s_header, 14, 10);

  lv_obj_t *sep = lv_obj_create(card);
  lv_obj_remove_style_all(sep);
  lv_obj_set_size(sep, 380, 2);
  lv_obj_set_pos(sep, 2, 36);
  lv_obj_set_style_bg_color(sep, theme::headingButton(), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(sep, LV_OPA_40, LV_PART_MAIN);

  // ISO 7010 M025, the sign the current display shows (120 x 120).
  lv_obj_t *img = lv_img_create(card);
  lv_img_set_src(img, &ui_img_iso7010_m025_png);
  lv_obj_set_pos(img, 12, 46);

  s_title = lv_label_create(card);
  lv_obj_set_width(s_title, 226);
  lv_label_set_long_mode(s_title, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(s_title, &lv_font_montserrat_18, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_title, lv_color_hex(0x0055BB), LV_PART_MAIN);
  lv_label_set_text(s_title, "");
  lv_obj_set_pos(s_title, 144, 50);

  lv_obj_t *iso = lv_label_create(card);
  lv_label_set_text(iso, "ISO 7010 M025");
  lv_obj_set_style_text_font(iso, &lv_font_montserrat_12, LV_PART_MAIN);
  lv_obj_set_style_text_color(iso, lv_color_hex(0x999999), LV_PART_MAIN);
  lv_obj_set_pos(iso, 144, 146);

  s_body = lv_label_create(card);
  lv_obj_set_width(s_body, 356);
  lv_label_set_long_mode(s_body, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_font(s_body, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_body, lv_color_hex(0x333333), LV_PART_MAIN);
  lv_label_set_text(s_body, "");
  lv_obj_set_pos(s_body, 14, 172);

  // Minutes of the session: - value +, above the buttons.
  for (int i = 0; i < 2; i++) {
    const int dir = i == 0 ? -1 : +1;
    lv_obj_t *btn = lv_btn_create(card);
    lv_obj_set_size(btn, 60, 46);
    lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, dir * 110, -78);
    lv_obj_set_style_radius(btn, 8, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(btn, theme::headingButton(), LV_PART_MAIN);
    lv_obj_set_ext_click_area(btn, theme::kTouchExtNarrow);
    lv_obj_add_event_cb(btn, step_cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<intptr_t>(dir)));
    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, dir < 0 ? "-" : "+");
    lv_obj_set_style_text_font(l, &lv_font_montserrat_26, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_center(l);
  }
  s_minutes_label = lv_label_create(card);
  lv_obj_set_style_text_font(s_minutes_label, &lv_font_montserrat_26, LV_PART_MAIN);
  lv_label_set_text(s_minutes_label, "");
  lv_obj_align(s_minutes_label, LV_ALIGN_BOTTOM_MID, 0, -88);

  lv_obj_t *cancel =
      make_button(card, theme::panelLightGray(), lv_color_hex(0xFFFFFF), &s_cancel_label);
  lv_obj_align(cancel, LV_ALIGN_BOTTOM_LEFT, 12, -10);
  lv_obj_add_event_cb(cancel, [](lv_event_t *) { hide_dialog(); }, LV_EVENT_CLICKED, nullptr);

  // TURN ON in the blue and dark text of the current card.
  lv_obj_t *turn_on =
      make_button(card, theme::toggleTurnOn(), lv_color_hex(0x07111C), &s_turn_on_label);
  lv_obj_align(turn_on, LV_ALIGN_BOTTOM_RIGHT, -12, -10);
  lv_obj_add_event_cb(turn_on, turn_on_cb, LV_EVENT_CLICKED, nullptr);
}

void PhotoWarning_Show(int *minutes)
{
  s_minutes = minutes;
  refresh_texts();
  // The alarm list is on the top layer and would cover the card.
  AlarmLayer_CloseList();
  uiSetHidden(s_overlay, false);
  lv_obj_move_foreground(s_overlay);
}

void PhotoWarning_Hide(void)
{
  hide_dialog();
}

void PhotoWarning_Refresh(const UiFrame &)
{
  if (!lv_obj_has_flag(s_overlay, LV_OBJ_FLAG_HIDDEN)) {
    refresh_texts();
  }
}
