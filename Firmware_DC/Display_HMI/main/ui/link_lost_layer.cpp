#include "ui/link_lost_layer.h"

#include <cstdio>

#include "lvgl.h"

#include "alarm_ids.h"
#include "disp_alarm_view.h"
#include "ui/theme.h"

namespace {

// The flashing is sampled faster than the 200 ms refresh: at 200 ms the
// 750 ms half period of Table 2 would jitter by a fifth of its length.
constexpr uint32_t kFlashTimerMs = 50;

lv_obj_t *s_band        = nullptr;
lv_obj_t *s_label       = nullptr;
lv_obj_t *s_pause_btn   = nullptr;
lv_obj_t *s_pause_label = nullptr;
lv_obj_t *s_paused      = nullptr;
bool s_shown            = false;

void pause_cb(lv_event_t *)
{
  Communication_PauseLinkBuzzer();
}

void flash_cb(lv_timer_t *)
{
  if (!s_shown) {
    return;
  }
  // MEDIUM: the priority the board gives ALARM_HMI_LINK_LOST, and the
  // pattern the display's buzzer plays for it (DispLinkBuzzer).
  const bool on = dispAlarmFlashOn(ALARM_PRIORITY_MEDIUM, UiRoot_NowMs());
  uiSetBgColor(s_band, on ? theme::alarmMediumOn() : theme::alarmMediumOff());
}

} // namespace

void LinkLostLayer_Create(void)
{
  s_band = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_band);
  lv_obj_set_size(s_band, lv_pct(100), theme::kBandHeight);
  lv_obj_align(s_band, LV_ALIGN_TOP_MID, 0, 0);
  lv_obj_set_style_bg_opa(s_band, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_band, theme::alarmMediumOn(), LV_PART_MAIN);
  // Clickable with no action: a touch on the band stops here and does not
  // fall through to a control of the screen hidden below it.
  lv_obj_add_flag(s_band, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s_band, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_band, LV_OBJ_FLAG_HIDDEN);

  s_label = lv_label_create(s_band);
  lv_obj_set_width(s_label, 480);
  lv_label_set_long_mode(s_label, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(s_label, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_label, theme::alarmMediumText(), LV_PART_MAIN);
  lv_label_set_text(s_label, "");
  lv_obj_align(s_label, LV_ALIGN_LEFT_MID, 16, 0);

  s_pause_btn = lv_btn_create(s_band);
  lv_obj_set_size(s_pause_btn, 250, 42);
  lv_obj_align(s_pause_btn, LV_ALIGN_RIGHT_MID, -8, 0);
  lv_obj_set_style_radius(s_pause_btn, 8, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(s_pause_btn, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_pause_btn, lv_color_hex(0x1A1208), LV_PART_MAIN);
  lv_obj_add_event_cb(s_pause_btn, pause_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_set_ext_click_area(s_pause_btn, theme::kTouchExtSmall / 4);

  s_pause_label = lv_label_create(s_pause_btn);
  lv_obj_set_style_text_font(s_pause_label, &lv_font_montserrat_18, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_pause_label, theme::alarmMediumOn(), LV_PART_MAIN);
  lv_label_set_text(s_pause_label, "");
  lv_obj_center(s_pause_label);

  // In place of the button while the audio is paused: what is paused and for
  // how long (IEC 60601-1-8 6.8.4: the audio paused state is indicated).
  s_paused = lv_label_create(s_band);
  lv_obj_set_width(s_paused, 280);
  lv_label_set_long_mode(s_paused, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(s_paused, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
  lv_obj_set_style_text_font(s_paused, &lv_font_montserrat_18, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_paused, theme::alarmMediumText(), LV_PART_MAIN);
  lv_label_set_text(s_paused, "");
  lv_obj_align(s_paused, LV_ALIGN_RIGHT_MID, -16, 0);
  lv_obj_add_flag(s_paused, LV_OBJ_FLAG_HIDDEN);

  lv_timer_create(flash_cb, kFlashTimerMs, nullptr);
}

void LinkLostLayer_Refresh(const UiFrame &frame)
{
  const DispLinkSnapshot &snap = *frame.snap;
  s_shown                      = snap.lost;
  uiSetHidden(s_band, !s_shown);
  if (!s_shown) {
    return;
  }
  uiSetText(s_label, UiRoot_Text(STR_BOARD_LINK_LOST));
  uiSetText(s_pause_label, UiRoot_Text(STR_SILENCE_UC));

  uiSetHidden(s_pause_btn, snap.buzzer_paused);
  uiSetHidden(s_paused, !snap.buzzer_paused);
  if (snap.buzzer_paused) {
    // Rounded up: "0:00" while there is still some pause left would read as
    // "over".
    const uint32_t left_s = (snap.buzzer_pause_left_ms + 999u) / 1000u;
    char text[48];
    snprintf(text, sizeof(text), "%s %u:%02u", UiRoot_Text(STR_AUDIO_PAUSED),
             static_cast<unsigned>(left_s / 60u), static_cast<unsigned>(left_s % 60u));
    uiSetText(s_paused, text);
  }
}

bool LinkLostLayer_Shown(void)
{
  return s_shown;
}
