/*
 * Root of the user interface of the display (stage D1).
 *
 * Builds the screens and layers once and refreshes them from one LVGL timer
 * (kRefreshMs) with a copy of what the link task knows (DispLinkSnapshot).
 * The screens never read the link directly and never keep the state of the
 * therapy in their widgets: the board owns that state (decision A4 of the
 * plan), the screens only show the last copy and turn the operator's touches
 * into intents (Communication_SubmitIntent).
 *
 * Layers, from bottom to top:
 *   the main screen (screen_main), with its dialogs (photo_warning,
 *   confirm_off, menu_dialog, baby_screen, settings_dialog, time_dialog,
 *   baby_wizard and baby_exit) as children of the screen, or the lock screen (screen_lock,
 *   stage D3: 20 s without a touch or the padlock; disp_autolock decides);
 *   on lv_layer_top(): the result of the last command, the notices
 *   (UiRoot_Toast), the link-lost band
 *   (link_lost_layer) and the alarm band with its list (alarm_layer). Being on
 *   the top layer they stay visible on every screen and above any dialog
 *   (IEC 60601-1-8 6.3.2).
 *
 * Every function here runs in the user-interface task, with the LVGL lock
 * held (the LVGL timers run inside lv_timer_handler()).
 */
#pragma once

#include <cstdint>

#include "disp_command.h"
#include "protocol/CommTask.h"
#include "ui/i18n.h"

// What every refresh hands on to the screens.
struct UiFrame {
  const DispLinkSnapshot *snap;
  uint32_t now_ms;
  // The measurements of CTRL,TEL may be shown as current: link alive, a TEL
  // received and not older than the link timeout. Otherwise "--".
  bool tel_live;
  // The last CTRL,STATE may be shown as current (same rule).
  bool state_live;
  // The heater power of the last CTRL,DUTY may be shown as current (same rule).
  bool duty_live;
  // The HUMIDITY CONTROL and SERVICE REMINDER settings of the display (D6).
  bool humidity_enabled;
  bool service_reminder;
};

constexpr uint32_t kUiRefreshMs = 200;

// Creates every screen and layer and starts the refresh timer.
void UiRoot_Create(void);

// Language of the texts: the display's own setting (system/settings_store.h,
// stage D6), read from NVS before the screens are built.
ui_lang_t UiRoot_Lang(void);
const char *UiRoot_Text(ui_str_id_t id);

// Milliseconds of a monotonic clock, for the flashing and the timers of the
// screens.
uint32_t UiRoot_NowMs(void);

// Sends an intent of the operator and shows what happens to it: pending,
// done, or failed after DispCommandSender::kGiveUpMs. If it cannot even be
// built (no state, a stale state) it says the board is not answering and
// nothing is sent.
void UiRoot_Submit(const DispIntent &intent);

// A short notice to the operator, on the top layer for `ms` (stage D5): what
// a touch could not do and why ("Skin mode unavailable: connect the probe").
// Not for alarms: those are the alarm layer's.
void UiRoot_Toast(const char *text, uint32_t ms = 3000);

// Lock (stage D3, disp_autolock): the padlock of the main screen, a touch on
// the lock screen outside the prompt, and the finger on / off the prompt.
void UiRoot_LockNow(void);
void UiRoot_LockTouch(void);
void UiRoot_HoldStart(void);
void UiRoot_HoldEnd(void);
// DispAutolock::Mode as a number (0 unlocked, 1 locked, 2 prompt), readable
// from any task (bench).
int UiRoot_LockMode(void);
// The step of the baby wizard (DispWizard::Step as a number, 0 closed) and
// whether the exit dialog is open (1 or 0), readable from any task (bench).
int UiRoot_WizardStep(void);
int UiRoot_ExitOpen(void);
int UiRoot_ServiceOpen(void); // the ACTUATOR SERVICE view (stage D6)
