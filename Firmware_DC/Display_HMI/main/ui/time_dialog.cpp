#include "ui/time_dialog.h"

#include <cstdio>
#include <cstring>

#include "disp_time_entry.h"

#include "ui/alarm_layer.h"
#include "ui/baby_widgets.h"
#include "ui/theme.h"

namespace {

using namespace babyw;

constexpr int kCardW = 780, kCardH = 460;

const char *kKeys[] = {"1", "2", "3", "\n", "4", "5", "6", "\n", "7", "8", "9", "\n",
                       LV_SYMBOL_BACKSPACE, "0", ""};

Card s_card        = {};
lv_obj_t *s_title  = nullptr;
lv_obj_t *s_air    = nullptr;
lv_obj_t *s_mask   = nullptr;
lv_obj_t *s_hint   = nullptr;
lv_obj_t *s_clear  = nullptr;
lv_obj_t *s_apply  = nullptr;
lv_obj_t *s_result = nullptr;
// The time zone of the time typed (finding PRB-93): its heading, the zone
// picked and the keys that move it.
lv_obj_t *s_tz_title = nullptr;
lv_obj_t *s_tz_value = nullptr;
DispTzChoice s_tz;

char s_digits[kDispTimeDigits + 1] = "";
int s_count                        = 0;

const UiFrame *s_frame = nullptr;
UiFrame s_frame_copy   = {};

bool is_open()
{
  return s_card.overlay != nullptr && !lv_obj_has_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

void render_mask()
{
  char text[20];
  dispTimeEntryMask(s_digits, text, sizeof(text));
  uiSetText(s_mask, text);
}

void render_zone()
{
  char text[16];
  s_tz.text(text, sizeof(text));
  uiSetText(s_tz_value, text);
  // Grey while nothing is picked: it is not a zone yet.
  lv_obj_set_style_text_color(s_tz_value, s_tz.chosen() ? ink() : grey(), LV_PART_MAIN);
}

void clear_digits()
{
  s_count     = 0;
  s_digits[0] = '\0';
  render_mask();
}

void key_cb(lv_event_t *e)
{
  lv_obj_t *bm    = lv_event_get_target(e);
  const char *txt = lv_btnmatrix_get_btn_text(bm, lv_btnmatrix_get_selected_btn(bm));
  if (txt == nullptr) {
    return;
  }
  if (strcmp(txt, LV_SYMBOL_BACKSPACE) == 0) {
    if (s_count > 0) {
      s_digits[--s_count] = '\0';
    }
  } else if (txt[0] >= '0' && txt[0] <= '9' && s_count < kDispTimeDigits) {
    s_digits[s_count++] = txt[0];
    s_digits[s_count]   = '\0';
  }
  render_mask();
}

void apply_cb(lv_event_t *)
{
  DispTimeFields fields = {};
  unsigned day_max      = 0;
  char text[64];
  switch (dispTimeEntryCheck(s_digits, &fields, &day_max)) {
  case DispTimeCheck::Incomplete:
    UiRoot_Toast(UiRoot_Text(STR_FILL_DATE_TIME), 2500);
    return;
  case DispTimeCheck::Month:
    UiRoot_Toast(UiRoot_Text(STR_MONTH_OUT_OF_RANGE), 2500);
    return;
  case DispTimeCheck::Year:
    snprintf(text, sizeof(text), UiRoot_Text(STR_YEAR_OUT_OF_RANGE_FMT), kDispTimeYearMin % 100,
             kDispTimeYearMax % 100);
    UiRoot_Toast(text, 2500);
    return;
  case DispTimeCheck::Day:
    snprintf(text, sizeof(text), UiRoot_Text(STR_DAY_OUT_OF_RANGE_FMT), day_max);
    UiRoot_Toast(text, 2500);
    return;
  case DispTimeCheck::Hour:
    UiRoot_Toast(UiRoot_Text(STR_HOUR_OUT_OF_RANGE), 2500);
    return;
  case DispTimeCheck::Minute:
    UiRoot_Toast(UiRoot_Text(STR_MINUTE_OUT_OF_RANGE), 2500);
    return;
  case DispTimeCheck::Ok:
    break;
  }
  // No zone is proposed and none is assumed (finding PRB-93): the operator
  // picks it, or the time does not go.
  if (!s_tz.chosen()) {
    UiRoot_Toast(UiRoot_Text(STR_PICK_TIME_ZONE), 2500);
    return;
  }
  // false: an order still waits for its answer, or the queue is full. The
  // refresh shows "Sending..." and blocks APPLY while it waits.
  if (!Communication_SetTime(fields, s_tz.quarters())) {
    UiRoot_Toast(UiRoot_Text(STR_NO_BOARD_RESPONSE));
  }
}

} // namespace

void TimeDialog_Create(lv_obj_t *screen)
{
  s_card = cardCreate(screen);
  cardSize(s_card, kCardW, kCardH);
  lv_obj_t *c = s_card.content;

  s_title = label(c, &lv_font_montserrat_20, lv_color_hex(0x000000), "");
  lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 6);
  lv_obj_t *x = button(c, 46, 46, red(), LV_SYMBOL_CLOSE, [](lv_event_t *) { TimeDialog_Close(); });
  lv_obj_align(x, LV_ALIGN_TOP_RIGHT, 0, 0);

  // The air temperature stays in view on every screen that covers the main
  // one (IEC 60601-2-19 201.12.1.105).
  s_air = label(c, &lv_font_montserrat_16, lv_color_hex(0x000000), "");
  lv_obj_set_width(s_air, 130);
  lv_label_set_long_mode(s_air, LV_LABEL_LONG_DOT);
  lv_obj_align(s_air, LV_ALIGN_TOP_LEFT, 0, 10);

  lv_obj_t *field = lv_obj_create(c);
  lv_obj_set_size(field, 360, 56);
  lv_obj_align(field, LV_ALIGN_TOP_MID, 0, 36);
  lv_obj_set_style_radius(field, 8, LV_PART_MAIN);
  lv_obj_set_style_border_width(field, 2, LV_PART_MAIN);
  lv_obj_set_style_border_color(field, lv_color_hex(0xBBBBBB), LV_PART_MAIN);
  lv_obj_set_style_pad_all(field, 0, LV_PART_MAIN);
  lv_obj_clear_flag(field, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  s_mask = label(field, &lv_font_montserrat_30, ink(), "");
  lv_obj_center(s_mask);

  s_hint = label(c, &lv_font_montserrat_14, grey(), "");
  lv_obj_align(s_hint, LV_ALIGN_TOP_MID, 0, 98);

  s_clear = button(c, 150, 46, grey(), "", [](lv_event_t *) { clear_digits(); });
  lv_obj_align(s_clear, LV_ALIGN_TOP_LEFT, 6, 126);
  s_apply = button(c, 190, 46, green(), "", apply_cb);
  lv_obj_align(s_apply, LV_ALIGN_TOP_RIGHT, -6, 126);
  s_result = label(c, &lv_font_montserrat_18, ink(), "");
  lv_obj_align(s_result, LV_ALIGN_TOP_MID, 0, 138);

  // The time zone, to the right of the keys.
  s_tz_title = label(c, &lv_font_montserrat_14, grey(), "");
  lv_obj_set_width(s_tz_title, 160);
  lv_obj_set_style_text_align(s_tz_title, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_align(s_tz_title, LV_ALIGN_TOP_RIGHT, -2, 190);
  s_tz_value = label(c, &lv_font_montserrat_20, grey(), "");
  lv_obj_set_width(s_tz_value, 160);
  lv_obj_set_style_text_align(s_tz_value, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_align(s_tz_value, LV_ALIGN_TOP_RIGHT, -2, 212);
  lv_obj_t *down = button(
      c, 76, 56, grey(), "-1 h",
      [](lv_event_t *) {
        s_tz.stepHour(-1);
        render_zone();
      });
  lv_obj_align(down, LV_ALIGN_TOP_RIGHT, -86, 248);
  lv_obj_t *up = button(
      c, 76, 56, grey(), "+1 h",
      [](lv_event_t *) {
        s_tz.stepHour(+1);
        render_zone();
      });
  lv_obj_align(up, LV_ALIGN_TOP_RIGHT, -2, 248);
  lv_obj_t *quarter = button(
      c, 160, 46, grey(), "+15 min",
      [](lv_event_t *) {
        s_tz.cycleMinutes();
        render_zone();
      });
  lv_obj_align(quarter, LV_ALIGN_TOP_RIGHT, -2, 314);

  lv_obj_t *kb = lv_btnmatrix_create(c);
  lv_btnmatrix_set_map(kb, kKeys);
  lv_obj_set_size(kb, 420, 250);
  lv_obj_set_style_text_font(kb, &lv_font_montserrat_20, LV_PART_ITEMS);
  lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, -4);
  lv_obj_add_event_cb(kb, key_cb, LV_EVENT_VALUE_CHANGED, nullptr);
}

void TimeDialog_Open(void)
{
  // The alarm list is on the top layer and would cover the card.
  AlarmLayer_CloseList();
  // Always empty, as the current display: the time in force is in the
  // heading of the main screen, not here. And no zone picked (finding PRB-93).
  clear_digits();
  s_tz.reset();
  render_zone();
  lv_obj_clear_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_card.overlay);
  if (s_frame != nullptr) {
    TimeDialog_Refresh(*s_frame);
  }
}

void TimeDialog_Close(void)
{
  lv_obj_add_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

bool TimeDialog_IsOpen(void)
{
  return is_open();
}

void TimeDialog_Refresh(const UiFrame &frame)
{
  s_frame_copy = frame;
  s_frame      = &s_frame_copy;

  // The answer of the board, with the dialog open or not: the operator who
  // closed it still has to know what became of the time typed.
  const DispTimeRequest::Status status = frame.snap->time_req;
  switch (status) {
  case DispTimeRequest::Status::Accepted:
    UiRoot_Toast(UiRoot_Text(STR_TIME_SET));
    Communication_AcknowledgeTime();
    TimeDialog_Close();
    break;
  case DispTimeRequest::Status::Rejected:
    UiRoot_Toast(UiRoot_Text(STR_TIME_REJECTED));
    Communication_AcknowledgeTime();
    break;
  case DispTimeRequest::Status::NoAnswer:
    UiRoot_Toast(UiRoot_Text(STR_NO_BOARD_RESPONSE));
    Communication_AcknowledgeTime();
    break;
  default:
    break;
  }
  if (!is_open()) {
    return;
  }
  const bool waiting = status == DispTimeRequest::Status::Waiting;
  uiSetText(s_title, UiRoot_Text(STR_ADJUST_TIME_UC));
  uiSetText(s_hint, UiRoot_Text(STR_DATE_TIME_HINT));
  uiSetText(s_tz_title, UiRoot_Text(STR_TIME_ZONE_UC));
  uiSetText(lv_obj_get_child(s_clear, 0), UiRoot_Text(STR_CLEAR_UC));
  uiSetText(lv_obj_get_child(s_apply, 0), UiRoot_Text(STR_APPLY_UC));
  uiSetText(s_result, waiting ? UiRoot_Text(STR_SENDING) : "");
  uiSetOpa(s_apply, waiting ? theme::kDisabledOpa : theme::kEnabledOpa);
  uiSetClickable(s_apply, !waiting);
  char text[24];
  airText(s_frame, text, sizeof(text));
  uiSetText(s_air, text);
}
