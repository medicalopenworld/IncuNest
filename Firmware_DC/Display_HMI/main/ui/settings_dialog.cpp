#include "ui/settings_dialog.h"

#include "disp_command.h"
#include "protocol.h"

#include "ui/alarm_layer.h"
#include "ui/baby_widgets.h"
#include "ui/screen_main.h"
#include "ui/theme.h"

namespace {

using namespace babyw;

constexpr int kCardW = 780, kCardH = 460;

Card s_card        = {};
lv_obj_t *s_title  = nullptr;
lv_obj_t *s_modes  = nullptr;
lv_obj_t *s_row    = nullptr;
lv_obj_t *s_switch = nullptr;

UiFrame s_frame_copy   = {};
const UiFrame *s_frame = nullptr;

bool is_open()
{
  return s_card.overlay != nullptr && !lv_obj_has_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

void switch_cb(lv_event_t *)
{
  const bool want = lv_obj_has_state(s_switch, LV_STATE_CHECKED);
  DispIntent intent = {};
  if (want) {
    if (s_frame != nullptr && s_frame->state_live &&
        s_frame->snap->state.skinProbeState != SKIN_PROBE_VALID) {
      // The next refresh puts the switch back.
      UiRoot_Toast(UiRoot_Text(STR_SKIN_MODE_UNAVAILABLE), 4000);
      return;
    }
    intent.kind = DispIntentKind::SkinEnable;
  } else {
    // Regulating by skin, the control goes on by air with the last air set
    // point of the main screen.
    intent.kind       = DispIntentKind::SkinDisable;
    intent.air_tenths = ScreenMain_AirProposal();
  }
  // Without a current state the sender refuses and the screen says the board
  // is not answering; the next refresh puts the switch back.
  UiRoot_Submit(intent);
}

void set_checked(lv_obj_t *sw, bool on)
{
  if (lv_obj_has_state(sw, LV_STATE_CHECKED) != on) {
    if (on) {
      lv_obj_add_state(sw, LV_STATE_CHECKED);
    } else {
      lv_obj_clear_state(sw, LV_STATE_CHECKED);
    }
  }
}

} // namespace

void SettingsDialog_Create(lv_obj_t *screen)
{
  s_card = cardCreate(screen);
  cardSize(s_card, kCardW, kCardH);

  s_title = label(s_card.content, &lv_font_montserrat_28, lv_color_hex(0x000000), "");
  lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 6);
  lv_obj_t *x = button(s_card.content, 44, 44, red(), LV_SYMBOL_CLOSE,
                       [](lv_event_t *) { SettingsDialog_Close(); });
  lv_obj_align(x, LV_ALIGN_TOP_RIGHT, 0, 0);

  s_modes = label(s_card.content, &lv_font_montserrat_20, ink(), "");
  lv_obj_align(s_modes, LV_ALIGN_TOP_LEFT, 20, 70);

  lv_obj_t *row = lv_obj_create(s_card.content);
  lv_obj_set_size(row, 720, 70);
  lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 104);
  lv_obj_set_style_radius(row, 8, LV_PART_MAIN);
  lv_obj_set_style_bg_color(row, lv_color_hex(0xEDF3F9), LV_PART_MAIN);
  lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
  s_row = label(row, &lv_font_montserrat_18, lv_color_hex(0x000000), "");
  lv_obj_align(s_row, LV_ALIGN_LEFT_MID, 4, 0);
  s_switch = lv_switch_create(row);
  lv_obj_set_size(s_switch, 90, 35); // as the current display
  lv_obj_align(s_switch, LV_ALIGN_RIGHT_MID, -4, 0);
  lv_obj_set_ext_click_area(s_switch, theme::kTouchExtNarrow);
  lv_obj_add_event_cb(s_switch, switch_cb, LV_EVENT_VALUE_CHANGED, nullptr);
}

void SettingsDialog_Open(void)
{
  // The alarm list is on the top layer and would cover the card.
  AlarmLayer_CloseList();
  lv_obj_clear_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_card.overlay);
  if (s_frame != nullptr) {
    SettingsDialog_Refresh(*s_frame);
  }
}

void SettingsDialog_Close(void)
{
  lv_obj_add_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

void SettingsDialog_Refresh(const UiFrame &frame)
{
  s_frame_copy = frame;
  s_frame      = &s_frame_copy;
  if (!is_open()) {
    return;
  }
  const DispLinkSnapshot &snap = *frame.snap;
  const bool live  = frame.state_live;
  const bool probe = live && snap.state.skinProbeState == SKIN_PROBE_VALID;
  // What was just asked while it is in flight, else what the board reports.
  bool on = live && snap.state.skinModeEnabled != 0;
  if (snap.cmd_status == DispCommandSender::Status::Pending) {
    if (snap.cmd_intent.kind == DispIntentKind::SkinEnable) {
      on = true;
    } else if (snap.cmd_intent.kind == DispIntentKind::SkinDisable) {
      on = false;
    }
  }
  uiSetText(s_title, UiRoot_Text(STR_SETTINGS));
  uiSetText(s_modes, UiRoot_Text(STR_MODES));
  // Without a probe the row says so, as the current display. The switch stays
  // while the mode is on, so that it can still be switched off.
  uiSetText(s_row, UiRoot_Text((probe || !live) ? STR_SKIN_MODE : STR_NO_SKIN_PROBE));
  uiSetHidden(s_switch, live && !probe && !on);
  uiSetOpa(s_switch, live ? theme::kEnabledOpa : theme::kDisabledOpa);
  uiSetClickable(s_switch, live);
  set_checked(s_switch, on);
}
