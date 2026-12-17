#include "ui/baby_exit.h"

#include <cstdio>

#include "alarm_ids.h"
#include "disp_profile.h"
#include "disp_wizard.h"

#include "protocol/CommTask.h"
#include "ui/alarm_layer.h"
#include "ui/baby_identity.h"
#include "ui/baby_widgets.h"
#include "ui/theme.h"

namespace {

using namespace babyw;

constexpr int kCardW = 520, kCardH = 400;
constexpr uint32_t kAnswerMs = 2000; // no retry: a resend would count twice
constexpr uint32_t kToastMs  = 3000;

enum class St : uint8_t { Closed, Reason, Outcome, Cause, WaitKangaroo, WaitDischarge };

DispExitWatch s_watch;
St s_st        = St::Closed;
uint32_t s_seq = 0; // the baby the dialog is about

DispProfileReplies s_base = {};
uint32_t s_deadline       = 0;

UiFrame s_frame_copy   = {};
const UiFrame *s_frame = nullptr;

Card s_card     = {};
lv_obj_t *s_air = nullptr;

const char *T(ui_str_id_t id)
{
  return UiRoot_Text(id);
}

void rebuild();

void close()
{
  s_st = St::Closed;
  lv_obj_clean(s_card.content);
  s_air = nullptr;
  lv_obj_add_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

void close_cb(lv_event_t *)
{
  close(); // nothing recorded
}

void send_and_wait(const char *line, St wait)
{
  Communication_ProfileReplies(&s_base);
  s_deadline = UiRoot_NowMs() + kAnswerMs;
  if (!Communication_SendProfileOrder(line)) {
    UiRoot_Toast(T(STR_NO_BOARD_RESPONSE), kToastMs);
    return;
  }
  s_st = wait;
  rebuild();
}

void mother_cb(lv_event_t *)
{
  char line[64];
  if (dispBuildProfileKangaroo(line, sizeof(line), s_seq) > 0) {
    send_and_wait(line, St::WaitKangaroo);
  }
}

void discharge_cb(lv_event_t *)
{
  s_st = St::Outcome;
  rebuild();
}

void discharge_send(uint8_t outcome, uint8_t cause)
{
  char line[64];
  if (dispBuildProfileDischarge(line, sizeof(line), s_seq, outcome, cause) > 0) {
    send_and_wait(line, St::WaitDischarge);
  }
}

void outcome_cb(lv_event_t *e)
{
  const uint8_t oc = static_cast<uint8_t>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  if (oc == kDispOutcomeDeceased) {
    s_st = St::Cause;
    rebuild();
    return;
  }
  discharge_send(oc, 0);
}

void cause_cb(lv_event_t *e)
{
  discharge_send(kDispOutcomeDeceased,
                 static_cast<uint8_t>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))));
}

// Title, the air temperature (it stays in view, IEC 60601-2-19 201.12.1.105)
// and the X; returns the column the buttons go in.
lv_obj_t *frame_of(const char *title)
{
  s_air = label(s_card.content, &lv_font_montserrat_16, lv_color_hex(0x000000), "");
  lv_obj_align(s_air, LV_ALIGN_TOP_LEFT, 0, 10);
  lv_obj_t *x = button(s_card.content, 46, 46, red(), LV_SYMBOL_CLOSE, close_cb);
  lv_obj_align(x, LV_ALIGN_TOP_RIGHT, 0, 0);

  lv_obj_t *col = lv_obj_create(s_card.content);
  lv_obj_remove_style_all(col);
  lv_obj_set_size(col, kCardW - 40, kCardH - 20 - 52);
  lv_obj_align(col, LV_ALIGN_TOP_MID, 0, 52);
  lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(col, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(col, 10, LV_PART_MAIN);
  lv_obj_t *t = label(col, &lv_font_montserrat_20, ink(), title);
  lv_obj_set_width(t, kCardW - 40);
  lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  return col;
}

void refresh_air()
{
  if (s_air == nullptr) {
    return;
  }
  char text[32];
  airText(s_frame, text, sizeof(text));
  uiSetText(s_air, text);
}

void rebuild()
{
  lv_obj_clean(s_card.content);
  s_air = nullptr;
  const int w = kCardW - 40;
  switch (s_st) {
  case St::Closed:
    return;
  case St::Reason: {
    char name[kDispBabyNameLen], title[96];
    if (BabyIdentity_Get(s_seq, name, sizeof(name), nullptr, 0)) {
      snprintf(title, sizeof(title), T(STR_EXIT_IDLE_NAMED_FMT), name);
    } else {
      snprintf(title, sizeof(title), "%s", T(STR_EXIT_IDLE_ANON));
    }
    lv_obj_t *col = frame_of(title);
    button(col, w, 90, blue(), T(STR_WITH_THE_MOTHER), mother_cb, nullptr, &lv_font_montserrat_20);
    button(col, w, 90, amber(), T(STR_DISCHARGE_UC), discharge_cb, nullptr, &lv_font_montserrat_20);
    break;
  }
  case St::Outcome: {
    lv_obj_t *col = frame_of(T(STR_REASON_FOR_DISCHARGE));
    struct Item {
      ui_str_id_t text;
      uint8_t code;
      lv_color_t color;
    };
    const Item items[4] = {{STR_OUTCOME_SURVIVED_UC, kDispOutcomeSurvived, green()},
                           {STR_OUTCOME_DIED_UC, kDispOutcomeDeceased, red()},
                           {STR_OUTCOME_TRANSFER_UC, kDispOutcomeTransferred, blue()},
                           {STR_OUTCOME_UNKNOWN_UC, kDispOutcomeUnknown, grey()}};
    for (const Item &it : items) {
      button(col, w, 52, it.color, T(it.text), outcome_cb,
             reinterpret_cast<void *>(intptr_t(it.code)));
    }
    break;
  }
  case St::Cause: {
    lv_obj_t *col = frame_of(T(STR_CAUSE_OF_DEATH));
    lv_obj_add_flag(col, LV_OBJ_FLAG_SCROLLABLE);
    static const ui_str_id_t kCause[6] = {STR_CAUSE_PREMATURITY_UC, STR_CAUSE_ASPHYXIA_UC,
                                          STR_CAUSE_SEPSIS_UC,      STR_CAUSE_MALFORMATION_UC,
                                          STR_CAUSE_HYPOTHERMIA_UC, STR_CAUSE_OTHER_UC};
    for (int i = 0; i < 6; i++) {
      button(col, w, 44, blue(), T(kCause[i]), cause_cb, reinterpret_cast<void *>(intptr_t(i + 1)));
    }
    break;
  }
  case St::WaitKangaroo:
  case St::WaitDischarge:
    frame_of(T(STR_LOADING));
    break;
  }
  refresh_air();
}

void open(uint32_t seq)
{
  s_seq = seq;
  s_st  = St::Reason;
  // The alarm list is on the top layer and would cover the card.
  AlarmLayer_CloseList();
  lv_obj_clear_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_card.overlay);
  rebuild();
}

void back_to_reason(ui_str_id_t why)
{
  UiRoot_Toast(T(why), kToastMs);
  s_st = St::Reason;
  rebuild();
}

} // namespace

void BabyExit_Create(lv_obj_t *screen)
{
  s_card = cardCreate(screen);
  cardSize(s_card, kCardW, kCardH);
}

bool BabyExit_IsOpen(void)
{
  return s_st != St::Closed;
}

void BabyExit_NoteLocked(void)
{
  if (s_st == St::Outcome || s_st == St::Cause) {
    s_st = St::Reason;
    rebuild();
  }
}

void BabyExit_Refresh(const UiFrame &frame)
{
  s_frame_copy = frame;
  s_frame      = &s_frame_copy;

  // Only a current state says what runs: with the link lost nothing is
  // concluded, and the therapies are seen again when it comes back.
  if (frame.state_live) {
    const DispState &st = frame.snap->state;
    const bool blocked  = AlarmLayer_HighestPriority() >= ALARM_PRIORITY_HIGH;
    const uint32_t seq  = s_watch.update(dispAnyTherapy(st), st.activeSeq, blocked, frame.now_ms);
    if (seq != 0 && s_st == St::Closed) {
      open(seq);
    }
  }
  if (s_st == St::Closed) {
    return;
  }

  DispProfileReplies r{};
  Communication_ProfileReplies(&r);
  const bool timed_out = static_cast<int32_t>(frame.now_ms - s_deadline) >= 0;
  if (s_st == St::WaitKangaroo || s_st == St::WaitDischarge) {
    if (r.ack_seq != s_base.ack_seq) {
      if (r.ack == 0) {
        // Refused: the baby stays as it was on the board.
        back_to_reason(s_st == St::WaitDischarge ? STR_DISCHARGE_REFUSED : STR_OPERATION_REFUSED);
      } else if (r.ack != s_seq) {
        s_base.ack_seq = r.ack_seq; // the answer to another order: not ours
      } else if (s_st == St::WaitDischarge) {
        BabyIdentity_Forget(s_seq);
        UiRoot_Toast(T(STR_BABY_DISCHARGED), kToastMs);
        close();
      } else {
        close(); // out with the mother: the baby stays active
      }
    } else if (timed_out) {
      back_to_reason(STR_NO_BOARD_RESPONSE);
    }
  }
  refresh_air();
}
