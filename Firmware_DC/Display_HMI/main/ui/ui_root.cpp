#include "ui/ui_root.h"

#include "esp_timer.h"
#include "lvgl.h"

#include "protocol.h"
#include "ui/alarm_layer.h"
#include "ui/confirm_off.h"
#include "ui/link_lost_layer.h"
#include "ui/photo_warning.h"
#include "ui/screen_main.h"
#include "ui/theme.h"

namespace {

// Several kB: static, never on the stack of the user-interface task.
DispLinkSnapshot s_snap = {};

ui_lang_t s_lang = UI_LANG_FALLBACK;

// --- Result of the last command (a chip at the bottom of the top layer) -----
//
// Confirmed is shown for kDoneHoldMs and Failed for kFailedHoldMs; then the
// screen acknowledges it (Communication_AcknowledgeIntent), which takes the
// sender back to Idle. A message of the screen itself (an intent that could
// not be built) is shown for kLocalHoldMs and wins over the sender's status,
// being the newer news.
constexpr uint32_t kDoneHoldMs   = 2000;
constexpr uint32_t kFailedHoldMs = 5000;
constexpr uint32_t kLocalHoldMs  = 4000;

lv_obj_t *s_status       = nullptr;
lv_obj_t *s_status_label = nullptr;
uint32_t s_result_since  = 0;
bool s_result_shown      = false;
bool s_local_active      = false;
uint32_t s_local_since   = 0;
ui_str_id_t s_local_text = STR_NO_BOARD_RESPONSE;

void status_create()
{
  s_status = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_status);
  // Bottom of the right column (over the humidity arrows for a few seconds),
  // never over the temperature panel: the air temperature stays in view
  // (IEC 60601-2-19 201.12.1.105).
  lv_obj_set_size(s_status, 376, 44);
  lv_obj_align(s_status, LV_ALIGN_BOTTOM_RIGHT, -12, -6);
  lv_obj_set_style_radius(s_status, 10, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_status, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_status, theme::statusPending(), LV_PART_MAIN);
  lv_obj_clear_flag(s_status, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_status, LV_OBJ_FLAG_HIDDEN);

  s_status_label = lv_label_create(s_status);
  lv_obj_set_width(s_status_label, 360);
  lv_label_set_long_mode(s_status_label, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(s_status_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_set_style_text_font(s_status_label, &lv_font_montserrat_18, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_status_label, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_label_set_text(s_status_label, "");
  lv_obj_center(s_status_label);
}

void status_show(ui_str_id_t text, lv_color_t bg)
{
  uiSetText(s_status_label, UiRoot_Text(text));
  uiSetBgColor(s_status, bg);
  uiSetHidden(s_status, false);
}

void status_refresh(uint32_t now)
{
  if (s_local_active && static_cast<int32_t>(now - s_local_since) >= static_cast<int32_t>(kLocalHoldMs)) {
    s_local_active = false;
  }

  bool shown = false;
  switch (s_snap.cmd_status) {
    case DispCommandSender::Status::Pending:
      s_result_shown = false;
      if (!s_local_active) {
        status_show(STR_SENDING, theme::statusPending());
        shown = true;
      }
      break;
    case DispCommandSender::Status::Confirmed:
    case DispCommandSender::Status::Failed: {
      const bool failed = s_snap.cmd_status == DispCommandSender::Status::Failed;
      if (!s_result_shown) {
        s_result_shown = true;
        s_result_since = now;
      }
      const uint32_t hold = failed ? kFailedHoldMs : kDoneHoldMs;
      if (static_cast<int32_t>(now - s_result_since) >= static_cast<int32_t>(hold)) {
        // Shown long enough: the sender goes back to Idle. The next snapshot
        // already says so.
        Communication_AcknowledgeIntent();
        s_result_shown = false;
      } else if (!s_local_active) {
        if (failed) {
          status_show(STR_OPERATION_REFUSED, theme::statusFailed());
        } else {
          status_show(STR_SVC_DONE_UC, theme::statusDone());
        }
        shown = true;
      }
      break;
    }
    case DispCommandSender::Status::Idle:
    default:
      s_result_shown = false;
      break;
  }

  if (s_local_active) {
    status_show(s_local_text, theme::statusFailed());
    shown = true;
  }
  if (!shown) {
    uiSetHidden(s_status, true);
  }
}

void refresh_cb(lv_timer_t *)
{
  // Copies under the lock of the link task: no UART, no I2C, no flash, so it
  // may run with the LVGL lock held (ARQ-LOCK-001 of the plan).
  Communication_Snapshot(&s_snap);
  const uint32_t now = UiRoot_NowMs();

  if (s_snap.state_known && UI_LangIsValid(s_snap.state.language)) {
    s_lang = static_cast<ui_lang_t>(s_snap.state.language);
  }

  UiFrame frame  = {};
  frame.snap     = &s_snap;
  frame.now_ms   = now;
  // A measurement or a state older than the link timeout is not current: the
  // screen says "--" instead of showing an old figure as if it were live.
  frame.tel_live = s_snap.alive && s_snap.tel_known &&
                   s_snap.tel_age_ms <= PROTO_BOARD_LINK_TIMEOUT_MS;
  frame.state_live = s_snap.alive && s_snap.state_known &&
                     s_snap.state_age_ms <= PROTO_BOARD_LINK_TIMEOUT_MS;
  frame.duty_live = s_snap.alive && s_snap.duty_known &&
                    s_snap.duty_age_ms <= PROTO_BOARD_LINK_TIMEOUT_MS;

  ScreenMain_Refresh(frame);
  PhotoWarning_Refresh(frame);
  ConfirmOff_Refresh(frame);
  LinkLostLayer_Refresh(frame);
  AlarmLayer_Refresh(frame);
  status_refresh(now);
}

} // namespace

void UiRoot_Create(void)
{
  lv_disp_t *disp = lv_disp_get_default();
  // The theme of the current display (ui_init() of ElementsCreation.cpp):
  // light, blue and red, Montserrat 14 by default.
  lv_theme_t *th = lv_theme_default_init(disp, lv_palette_main(LV_PALETTE_BLUE),
                                         lv_palette_main(LV_PALETTE_RED), false, LV_FONT_DEFAULT);
  lv_disp_set_theme(disp, th);

  lv_obj_t *screen = ScreenMain_Create();
  PhotoWarning_Create(screen);
  ConfirmOff_Create(screen);

  // Top layer, bottom to top: the alarm band is created last so that it is
  // drawn above everything else.
  status_create();
  LinkLostLayer_Create();
  AlarmLayer_Create();

  lv_scr_load(screen);

  // First refresh now, so that the first frame drawn already shows "--" and
  // not the placeholders of the widgets.
  refresh_cb(nullptr);
  lv_timer_create(refresh_cb, kUiRefreshMs, nullptr);
}

ui_lang_t UiRoot_Lang(void)
{
  return s_lang;
}

const char *UiRoot_Text(ui_str_id_t id)
{
  return UI_StrIn(id, s_lang);
}

uint32_t UiRoot_NowMs(void)
{
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

void UiRoot_Submit(const DispIntent &intent)
{
  const DispBuild result = Communication_SubmitIntent(intent);
  if (result == DispBuild::Ok) {
    s_local_active = false;
    return;
  }
  // Nothing was sent. Without a current state there is no base for a command
  // (decision A4): the board is not answering. Busy: another order is still
  // in flight, and "refused, try again" is what the operator must do once
  // the chip leaves "Sending...". Anything else would be a value the screen
  // should not have offered.
  s_local_text   = (result == DispBuild::NoState || result == DispBuild::StaleState)
                       ? STR_NO_BOARD_RESPONSE
                       : STR_OPERATION_REFUSED;
  s_local_active = true;
  s_local_since  = UiRoot_NowMs();
  status_refresh(s_local_since);
}
