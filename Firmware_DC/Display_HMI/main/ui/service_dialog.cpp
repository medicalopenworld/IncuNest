#include "ui/service_dialog.h"

#include <cstdint>
#include <cstdio>

#include "esp_timer.h"

#include "disp_service.h"

#include "ui/alarm_layer.h"
#include "ui/baby_exit.h"
#include "ui/baby_screen.h"
#include "ui/baby_widgets.h"
#include "ui/baby_wizard.h"
#include "ui/menu_dialog.h"
#include "ui/settings_dialog.h"
#include "ui/theme.h"
#include "ui/time_dialog.h"
#include "ui/trend_dialog.h"

namespace {

using namespace babyw;
using Done = DispServiceData::Done;

constexpr int kCardW = 780, kCardH = 460;
constexpr int kRowY = 40, kRowStep = 74, kRowH = 68;
constexpr uint32_t kDueColor = 0xB26A00, kOkColor = 0x0B2E4F;

const ui_str_id_t kName[SVC_COUNT] = {STR_SVC_HEATER, STR_SVC_FAN, STR_SVC_HUMIDIFIER,
                                      STR_SVC_PHOTO};

Card s_card         = {};
lv_obj_t *s_title   = nullptr;
lv_obj_t *s_air     = nullptr;
lv_obj_t *s_no_data = nullptr;
lv_obj_t *s_hint    = nullptr;
lv_obj_t *s_bottom  = nullptr; // LATER or CLOSE

struct Row {
  lv_obj_t *box, *head, *sub, *done, *confirm, *cancel;
};
Row s_row[SVC_COUNT] = {};

int s_armed          = -1; // actuator whose DONE waits for CONFIRM
bool s_check_on_open = false;
bool s_enabled_seen  = true;
DispServiceReminder s_reminder;

UiFrame s_frame_copy   = {};
const UiFrame *s_frame = nullptr;

bool is_open()
{
  return s_card.overlay != nullptr && !lv_obj_has_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

// Monotonic seconds: LATER does not depend on having the time.
uint32_t now_s()
{
  return static_cast<uint32_t>(esp_timer_get_time() / 1000000);
}

int id_of(lv_event_t *e)
{
  return static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
}

void done_cb(lv_event_t *e)
{
  if (s_frame != nullptr && s_frame->snap->service.done() == Done::Waiting) {
    return;
  }
  s_armed = id_of(e); // first touch: only arms the confirmation
}

void cancel_cb(lv_event_t *)
{
  s_armed = -1;
}

void confirm_cb(lv_event_t *e)
{
  const int id = id_of(e);
  s_armed      = -1;
  // false: no current state of the board, or another DONE still waits. The
  // outcome of an order sent arrives in the refresh.
  if (!Communication_ServiceDone(static_cast<uint8_t>(id))) {
    UiRoot_Toast(UiRoot_Text(STR_NO_BOARD_RESPONSE));
  }
}

void bottom_cb(lv_event_t *)
{
  if (s_frame != nullptr) {
    const uint32_t due = s_frame->snap->service.dueMask();
    if (s_reminder.shouldWarn(s_frame->service_reminder, due, now_s())) {
      s_reminder.snooze(due, now_s()); // LATER
    }
  }
  ServiceDialog_Close();
}

void build_row(lv_obj_t *content, int id)
{
  Row &r = s_row[id];
  r.box  = lv_obj_create(content);
  lv_obj_set_size(r.box, 760, kRowH);
  lv_obj_align(r.box, LV_ALIGN_TOP_LEFT, 0, kRowY + id * kRowStep);
  lv_obj_set_style_radius(r.box, 8, LV_PART_MAIN);
  lv_obj_set_style_bg_color(r.box, lv_color_hex(0xEDF3F9), LV_PART_MAIN);
  lv_obj_set_style_border_width(r.box, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_all(r.box, 0, LV_PART_MAIN);
  lv_obj_clear_flag(r.box, LV_OBJ_FLAG_SCROLLABLE);

  r.head = label(r.box, &lv_font_montserrat_18, lv_color_hex(0x000000), "");
  lv_label_set_recolor(r.head, true);
  lv_obj_align(r.head, LV_ALIGN_TOP_LEFT, 12, 9);
  r.sub = label(r.box, &lv_font_montserrat_14, lv_color_hex(0x666666), "");
  lv_obj_align(r.sub, LV_ALIGN_TOP_LEFT, 12, 39);

  void *user = reinterpret_cast<void *>(static_cast<intptr_t>(id));
  r.done     = button(r.box, 110, 36, lv_color_hex(0x9E9E9E), "", done_cb, user);
  lv_obj_align(r.done, LV_ALIGN_RIGHT_MID, -12, 0);
  r.confirm = button(r.box, 140, 36, lv_color_hex(0x2E7D32), "", confirm_cb, user);
  lv_obj_align(r.confirm, LV_ALIGN_RIGHT_MID, -12, 0);
  r.cancel = button(r.box, 120, 36, lv_color_hex(0x9E9E9E), "", cancel_cb, user);
  lv_obj_align(r.cancel, LV_ALIGN_RIGHT_MID, -164, 0);
}

void refresh_row(int id, const DispServiceData &svc, bool waiting)
{
  Row &r           = s_row[id];
  uint32_t hours = 0, threshold = 0;
  const bool known = svc.get(static_cast<uint8_t>(id), &hours, &threshold);
  uiSetHidden(r.box, !known);
  if (!known) {
    return;
  }
  const bool due = svc.isDue(static_cast<uint8_t>(id));
  char text[96];
  snprintf(text, sizeof(text), "%s - #%06lX %s#", UiRoot_Text(kName[id]),
           static_cast<unsigned long>(due ? kDueColor : kOkColor),
           UiRoot_Text(due ? STR_MAINT_DUE_NOW : STR_MAINT_UP_TO_DATE));
  uiSetText(r.head, text);
  // The total of the life, which a service never sets to zero, the hours at
  // which the last one was noted, and those at which the next is due
  // (finding PRB-95).
  const uint32_t life = svc.lifeHours(static_cast<uint8_t>(id));
  const uint32_t at   = svc.servicedAtHours(static_cast<uint8_t>(id));
  if (threshold != 0) {
    const uint32_t due_at = (at > UINT32_MAX - threshold) ? UINT32_MAX : at + threshold;
    snprintf(text, sizeof(text), UiRoot_Text(STR_SVC_HOURS_FMT), static_cast<unsigned long>(life),
             static_cast<unsigned long>(at), static_cast<unsigned long>(due_at));
  } else {
    snprintf(text, sizeof(text), UiRoot_Text(STR_SVC_HOURS_NOLIMIT_FMT),
             static_cast<unsigned long>(life), static_cast<unsigned long>(at));
  }
  uiSetText(r.sub, text);

  const bool armed = s_armed == id;
  uiSetHidden(r.done, armed);
  uiSetHidden(r.confirm, !armed);
  uiSetHidden(r.cancel, !armed);
  uiSetText(lv_obj_get_child(r.done, 0), UiRoot_Text(STR_SVC_DONE_UC));
  uiSetText(lv_obj_get_child(r.confirm, 0), UiRoot_Text(STR_SVC_CONFIRM_UC));
  uiSetText(lv_obj_get_child(r.cancel, 0), UiRoot_Text(STR_CANCEL_UC));
  uiSetBgColor(r.done, lv_color_hex(due ? 0x2E7D32 : 0x9E9E9E));
  // One DONE at a time: the others wait for the answer of the board.
  uiSetOpa(r.done, waiting ? theme::kDisabledOpa : theme::kEnabledOpa);
  uiSetClickable(r.done, !waiting);
}

// An alarm, or a board that is not heard, comes first: the view gives way.
bool must_yield(const UiFrame &frame)
{
  const DispState &st = frame.snap->state;
  return !frame.state_live || st.alarmBitmask != 0 || st.latchedBitmask != 0;
}

bool something_else_open()
{
  return MenuDialog_IsOpen() || SettingsDialog_IsOpen() || TimeDialog_IsOpen() ||
         BabyScreen_IsOpen() || BabyWizard_IsOpen() || BabyExit_IsOpen() ||
         AlarmLayer_ListOpen() || TrendDialog_IsOpen();
}

} // namespace

void ServiceDialog_Create(lv_obj_t *screen)
{
  s_card = cardCreate(screen);
  cardSize(s_card, kCardW, kCardH);
  lv_obj_t *c = s_card.content;

  s_title = label(c, &lv_font_montserrat_20, lv_color_hex(0x000000), "");
  lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 6);
  // The air temperature stays in view on every screen that covers the main
  // one (IEC 60601-2-19 201.12.1.105).
  s_air = label(c, &lv_font_montserrat_16, lv_color_hex(0x000000), "");
  lv_obj_set_width(s_air, 130);
  lv_label_set_long_mode(s_air, LV_LABEL_LONG_DOT);
  lv_obj_align(s_air, LV_ALIGN_TOP_LEFT, 0, 10);

  s_no_data = label(c, &lv_font_montserrat_18, lv_color_hex(0x666666), "");
  lv_obj_align(s_no_data, LV_ALIGN_CENTER, 0, -30);

  for (int id = 0; id < SVC_COUNT; id++) {
    build_row(c, id);
  }

  s_hint = label(c, &lv_font_montserrat_14, lv_color_hex(0x666666), "");
  lv_obj_set_width(s_hint, 570);
  lv_label_set_long_mode(s_hint, LV_LABEL_LONG_WRAP);
  lv_obj_align(s_hint, LV_ALIGN_TOP_LEFT, 4, kRowY + SVC_COUNT * kRowStep + 2);

  s_bottom = button(c, 170, 46, lv_color_hex(0x888888), "", bottom_cb);
  lv_obj_align(s_bottom, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

void ServiceDialog_Open(void)
{
  // The alarm list is on the top layer and would cover the card.
  AlarmLayer_CloseList();
  s_armed = -1;
  Communication_RequestService(); // fresh hours while it is looked at
  lv_obj_clear_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_card.overlay);
  if (s_frame != nullptr) {
    ServiceDialog_Refresh(*s_frame);
  }
}

void ServiceDialog_Close(void)
{
  s_armed = -1; // a DONE half confirmed is not kept
  lv_obj_add_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

bool ServiceDialog_IsOpen(void)
{
  return is_open();
}

void ServiceDialog_NoteUnlocked(void)
{
  s_check_on_open = true;
}

void ServiceDialog_Refresh(const UiFrame &frame)
{
  s_frame_copy = frame;
  s_frame      = &s_frame_copy;
  const DispServiceData &svc = frame.snap->service;

  // What became of a DONE, with the view open or not: "recorded" only when
  // the board reported the hours at zero.
  switch (svc.done()) {
  case Done::Recorded:
    UiRoot_Toast(UiRoot_Text(STR_SVC_LOGGED));
    Communication_AcknowledgeService();
    break;
  case Done::NotRecorded:
    UiRoot_Toast(UiRoot_Text(STR_SVC_NOT_LOGGED), 5000);
    Communication_AcknowledgeService();
    break;
  default:
    break;
  }

  // The SERVICE REMINDER switch changed: an old LATER is not carried over.
  if (frame.service_reminder != s_enabled_seen) {
    s_enabled_seen = frame.service_reminder;
    s_reminder.clear();
  }

  // After an unlock, once: the reminder opens by itself over a quiet main
  // screen. Never over an alarm or over what the operator left open.
  if (s_check_on_open) {
    s_check_on_open = false;
    if (!is_open() && !must_yield(frame) && !something_else_open() &&
        s_reminder.shouldWarn(frame.service_reminder, svc.dueMask(), now_s())) {
      ServiceDialog_Open();
      return; // Open() refreshed
    }
  }
  if (!is_open()) {
    return;
  }
  if (must_yield(frame)) {
    ServiceDialog_Close();
    return;
  }

  const bool waiting = svc.done() == Done::Waiting;
  uiSetText(s_title, UiRoot_Text(STR_SVC_TITLE));
  uiSetText(s_no_data, UiRoot_Text(STR_SVC_NO_DATA));
  uiSetHidden(s_no_data, svc.hasData());
  for (int id = 0; id < SVC_COUNT; id++) {
    refresh_row(id, svc, waiting);
  }
  uiSetText(s_hint, UiRoot_Text(STR_SVC_HINT));
  uiSetHidden(s_hint, !svc.hasData());
  const bool warn = s_reminder.shouldWarn(frame.service_reminder, svc.dueMask(), now_s());
  uiSetText(lv_obj_get_child(s_bottom, 0), UiRoot_Text(warn ? STR_MAINT_LATER_UC : STR_CLOSE_UC));
  char text[24];
  airText(s_frame, text, sizeof(text));
  uiSetText(s_air, text);
}
