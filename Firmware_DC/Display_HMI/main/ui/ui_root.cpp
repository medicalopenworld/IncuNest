#include "ui/ui_root.h"

#include <atomic>

#include "disp_autolock.h"
#include "disp_vitals.h"
#include "esp_timer.h"
#include "lvgl.h"

#include "protocol.h"
#include "system/settings_store.h"
#include "ui/alarm_layer.h"
#include "ui/baby_exit.h"
#include "ui/baby_identity.h"
#include "ui/baby_screen.h"
#include "ui/baby_wizard.h"
#include "ui/confirm_off.h"
#include "ui/link_lost_layer.h"
#include "ui/menu_dialog.h"
#include "ui/photo_warning.h"
#include "ui/screen_lock.h"
#include "ui/screen_main.h"
#include "ui/settings_dialog.h"
#include "ui/hw_test_dialog.h"
#include "ui/service_dialog.h"
#include "ui/theme.h"
#include "ui/time_dialog.h"
#include "ui/trend_dialog.h"

namespace {

// Several kB: static, never on the stack of the user-interface task.
DispLinkSnapshot s_snap = {};

ui_lang_t s_lang = UI_LANG_FALLBACK;
uint32_t s_store_failures = 0;

// --- Lock (stage D3) ----------------------------------------------------------
//
// Polled more often than the refresh: the progress of the hold is drawn from
// it, and the waveform (50 Hz) is drained here.
constexpr uint32_t kLockPollMs = 40;
lv_obj_t *s_main_screen  = nullptr;
lv_obj_t *s_lock_screen  = nullptr;
DispAutolock s_lock;
bool s_lock_shown = false; // the lock screen is the one loaded
std::atomic<uint8_t> s_lock_mode_pub{0}; // for the bench (another task)
std::atomic<uint8_t> s_wizard_step_pub{0};
std::atomic<uint8_t> s_exit_open_pub{0};
std::atomic<uint8_t> s_service_open_pub{0};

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

// --- Notices (stage D5) -----------------------------------------------------------
//
// As the toast of the current display (UI_ShowToast of UITask.cpp): orange,
// at the bottom of the top layer.
lv_obj_t *s_toast       = nullptr;
uint32_t s_toast_until  = 0;

void toast_create()
{
  s_toast = lv_label_create(lv_layer_top());
  lv_obj_set_width(s_toast, 460);
  lv_label_set_long_mode(s_toast, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(s_toast, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_set_style_text_font(s_toast, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_toast, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_toast, lv_color_hex(0xFF8C00), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_toast, LV_OPA_90, LV_PART_MAIN);
  lv_obj_set_style_pad_all(s_toast, 16, LV_PART_MAIN);
  lv_obj_set_style_radius(s_toast, 8, LV_PART_MAIN);
  lv_label_set_text(s_toast, "");
  lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -24);
  lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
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

  // The language is the display's own setting (stage D6), not what the board
  // reports: the link task sends it to the board.
  const DispSettings settings = SettingsStore_Get();
  if (UI_LangIsValid(settings.language)) {
    s_lang = static_cast<ui_lang_t>(settings.language);
  }

  // A setting that could not be written went back to what it was (the store
  // task): the operator is told.
  SettingsStoreStatus store = {};
  SettingsStore_Status(&store);
  if (store.failures != s_store_failures) {
    s_store_failures = store.failures;
    UiRoot_Toast(UiRoot_Text(STR_SETTING_NOT_SAVED), 4000);
  }

  UiFrame frame  = {};
  frame.snap     = &s_snap;
  frame.humidity_enabled = settings.humidity_enabled;
  frame.service_reminder = settings.service_reminder;
  frame.now_ms   = now;
  // A measurement or a state older than the link timeout is not current: the
  // screen says "--" instead of showing an old figure as if it were live.
  frame.tel_live = s_snap.alive && s_snap.tel_known &&
                   s_snap.tel_age_ms <= PROTO_BOARD_LINK_TIMEOUT_MS;
  frame.state_live = s_snap.alive && s_snap.state_known &&
                     s_snap.state_age_ms <= PROTO_BOARD_LINK_TIMEOUT_MS;
  frame.duty_live = s_snap.alive && s_snap.duty_known &&
                    s_snap.duty_age_ms <= PROTO_BOARD_LINK_TIMEOUT_MS;

  // Before the screens: their headings name the baby in charge.
  BabyIdentity_Refresh(frame);
  ScreenMain_Refresh(frame);
  ScreenLock_Refresh(frame);
  PhotoWarning_Refresh(frame);
  ConfirmOff_Refresh(frame);
  BabyScreen_Refresh(frame);
  BabyWizard_Refresh(frame);
  BabyExit_Refresh(frame);
  SettingsDialog_Refresh(frame);
  MenuDialog_Refresh(frame);
  TimeDialog_Refresh(frame);
  ServiceDialog_Refresh(frame);
  HwTestDialog_Refresh(frame);
  TrendDialog_Refresh(frame); // also feeds the 24 h trend, open or not
  s_service_open_pub.store(ServiceDialog_IsOpen() ? 1 : 0, std::memory_order_relaxed);
  s_wizard_step_pub.store(static_cast<uint8_t>(BabyWizard_Step()), std::memory_order_relaxed);
  s_exit_open_pub.store(BabyExit_IsOpen() ? 1 : 0, std::memory_order_relaxed);
  LinkLostLayer_Refresh(frame);
  AlarmLayer_Refresh(frame);
  status_refresh(now);
  if (!lv_obj_has_flag(s_toast, LV_OBJ_FLAG_HIDDEN) &&
      static_cast<int32_t>(now - s_toast_until) >= 0) {
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
  }
}

void lock_cb(lv_timer_t *)
{
  const uint32_t now = UiRoot_NowMs();
  // The trend is a view to look at for longer than the 20 s of the lock.
  s_lock.poll(now, lv_disp_get_inactive_time(nullptr), AlarmLayer_ListOpen() || TrendDialog_IsOpen() || HwTestDialog_IsOpen());
  // Against the screen really loaded, not the state of the last pass: the
  // padlock changes the state before calling here (bench, 2026-12-15: the
  // state said locked and the main screen stayed).
  const bool locked = s_lock.locked();
  if (locked && !s_lock_shown) {
    // Whatever was open on the main screen is closed: a dialog left behind
    // would be found half done after the unlock. Nothing is sent.
    PhotoWarning_Hide();
    ConfirmOff_Hide();
    TimeDialog_Close(); // a date half typed is not kept behind the lock
    ServiceDialog_Close(); // nor a DONE half confirmed
    HwTestDialog_Close();  // nor a hardware test (it is aborted)
    TrendDialog_Close();
    // The baby profiles too: a discharge outcome panel left open would take
    // one touch after the unlock to discharge the baby. An order already
    // sent goes on at the board (BabyScreen_Close).
    BabyScreen_Close();
    MenuDialog_Close();
    SettingsDialog_Close();
    // The exit dialog and the baby wizard stay behind the lock, as in the
    // current display: the exit dialog is offered once per switching off,
    // and the wizard waits while the baby is weighed. The exit dialog goes
    // back to its first question, two touches away from a discharge.
    BabyExit_NoteLocked();
    lv_scr_load(s_lock_screen);
    s_lock_shown = true;
  } else if (!locked && s_lock_shown) {
    lv_scr_load(s_main_screen);
    s_lock_shown = false;
    ServiceDialog_NoteUnlocked(); // the service reminder may open now
  }
  ScreenLock_ShowPrompt(s_lock.mode(), s_lock.holdPermille(now));
  s_lock_mode_pub.store(static_cast<uint8_t>(s_lock.mode()), std::memory_order_relaxed);

  // The waveform is drawn whenever the probe is on the baby, also behind the
  // main screen, so that the lock screen opens with the last seconds.
  ScreenLock_DrainPpg(dispProbeApplied(s_snap.probe_known, s_snap.probe) && s_snap.alive);
}

} // namespace

void UiRoot_LockNow(void)
{
  s_lock.lockNow();
  lock_cb(nullptr);
}

void UiRoot_LockTouch(void)
{
  s_lock.touchLockScreen(UiRoot_NowMs());
  lock_cb(nullptr);
}

void UiRoot_HoldStart(void)
{
  s_lock.holdStart(UiRoot_NowMs());
}

void UiRoot_HoldEnd(void)
{
  s_lock.holdEnd(UiRoot_NowMs());
}

int UiRoot_LockMode(void)
{
  return s_lock_mode_pub.load(std::memory_order_relaxed);
}

int UiRoot_WizardStep(void)
{
  return s_wizard_step_pub.load(std::memory_order_relaxed);
}

int UiRoot_ServiceOpen(void)
{
  return s_service_open_pub.load(std::memory_order_relaxed);
}

int UiRoot_ExitOpen(void)
{
  return s_exit_open_pub.load(std::memory_order_relaxed);
}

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
  MenuDialog_Create(screen);
  BabyScreen_Create(screen);
  SettingsDialog_Create(screen);
  TimeDialog_Create(screen);
  ServiceDialog_Create(screen);
  HwTestDialog_Create(screen);
  TrendDialog_Create(screen);
  BabyWizard_Create(screen);
  BabyExit_Create(screen);
  s_main_screen = screen;
  s_lock_screen = ScreenLock_Create();

  // Top layer, bottom to top: the alarm band is created last so that it is
  // drawn above everything else.
  status_create();
  toast_create();
  LinkLostLayer_Create();
  AlarmLayer_Create();

  lv_scr_load(screen);

  // First refresh now, so that the first frame drawn already shows "--" and
  // not the placeholders of the widgets.
  refresh_cb(nullptr);
  lv_timer_create(refresh_cb, kUiRefreshMs, nullptr);
  lv_timer_create(lock_cb, kLockPollMs, nullptr);
}

ui_lang_t UiRoot_Lang(void)
{
  return s_lang;
}

const char *UiRoot_Text(ui_str_id_t id)
{
  return UI_StrIn(id, s_lang);
}

void UiRoot_Toast(const char *text, uint32_t ms)
{
  lv_label_set_text(s_toast, text);
  lv_obj_clear_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
  lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -24);
  s_toast_until = UiRoot_NowMs() + ms;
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
