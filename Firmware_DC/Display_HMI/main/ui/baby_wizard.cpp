#include "ui/baby_wizard.h"

#include <cstdio>
#include <cstring>

#include "alarm_ids.h"
#include "disp_command.h"
#include "disp_profile.h"
#include "protocol.h"

#include "protocol/CommTask.h"
#include "ui/alarm_layer.h"
#include "ui/baby_identity.h"
#include "ui/baby_widgets.h"
#include "ui/photo_warning.h"
#include "ui/theme.h"

LV_IMG_DECLARE(ui_img_baby_place_sensor_png); // 420 x 230: where the skin probe goes

namespace {

using namespace babyw;
using Step = DispWizard::Step;
using Note = DispWizard::Note;

// Cards of the current display (BabyWizard.cpp).
constexpr int kCardW = 640, kCardH = 420;       // loading, choice, sex
constexpr int kCardBigW = 780, kCardBigH = 460; // keypad steps and summary
constexpr uint32_t kToastMs      = 3000;
constexpr uint32_t kToastShortMs = 2500;
constexpr uint32_t kToastLongMs  = 4000;

DispWizard s_wiz;
BabyWizardStart s_start = {};
Step s_drawn            = Step::Closed;

// Copy of the last refresh (its snapshot is static in ui_root, so the pointer
// inside stays valid); event callbacks read it between refreshes.
UiFrame s_frame_copy  = {};
const UiFrame *s_frame = nullptr;

Card s_card       = {};
lv_obj_t *s_air   = nullptr;
lv_obj_t *s_ta    = nullptr;

const char *T(ui_str_id_t id)
{
  return UiRoot_Text(id);
}

bool state_live()
{
  return s_frame != nullptr && s_frame->state_live;
}

bool high_alarm()
{
  return AlarmLayer_HighestPriority() >= ALARM_PRIORITY_HIGH;
}

bool probe_valid()
{
  return state_live() && s_frame->snap->state.skinProbeState == SKIN_PROBE_VALID;
}

DispWizIn wiz_in()
{
  DispProfileReplies r{};
  Communication_ProfileReplies(&r);
  DispWizIn in{};
  in.now_ms           = UiRoot_NowMs();
  in.counts.list      = r.list_seq;
  in.counts.ack       = r.ack_seq;
  in.counts.range     = r.range_seq;
  in.counts.ack_value = r.ack;
  return in;
}

void flush_orders()
{
  char line[DispWizard::kLineMax];
  while (s_wiz.takeOrder(line, sizeof(line))) {
    Communication_SendProfileOrder(line);
  }
}

// --- Switching the therapy on --------------------------------------------------

// The profile orders are queued before the intent, and the link task sends
// them in that order: the board knows who the therapy is for before it starts.
void start_therapy(bool proposed)
{
  flush_orders();
  DispIntent intent = {};
  switch (s_start.target) {
  case DispWizTarget::Air:
    intent.kind       = DispIntentKind::TemperatureOn;
    intent.air_tenths = proposed ? s_wiz.proposalTenths() : s_start.air_tenths;
    UiRoot_Submit(intent);
    break;
  case DispWizTarget::Skin:
    intent.kind = DispIntentKind::TemperatureOnSkin;
    UiRoot_Submit(intent);
    break;
  case DispWizTarget::Humidity:
    intent.kind         = DispIntentKind::HumidityOn;
    intent.humidity_pct = s_start.humidity_pct;
    UiRoot_Submit(intent);
    break;
  case DispWizTarget::Phototherapy:
    // The eye protection warning comes next; only its TURN ON asks for the
    // lamp (IEC 60601-2-50 201.7.2.101).
    PhotoWarning_Show(s_start.photo_minutes);
    break;
  }
}

// --- Views ------------------------------------------------------------------------

void close_cb(lv_event_t *)
{
  BabyWizard_Close();
}

void set_card(bool big)
{
  cardSize(s_card, big ? kCardBigW : kCardW, big ? kCardBigH : kCardH);
}

// Heading of every view: title, air temperature on the left (it stays in
// view, IEC 60601-2-19 201.12.1.105), X on the right.
void heading(const char *title)
{
  lv_obj_t *t = label(s_card.content, &lv_font_montserrat_20, lv_color_hex(0x000000), title);
  lv_obj_set_width(t, 380);
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 6);
  lv_obj_t *x = button(s_card.content, 46, 46, red(), LV_SYMBOL_CLOSE, close_cb);
  lv_obj_align(x, LV_ALIGN_TOP_RIGHT, 0, 0);
  s_air = label(s_card.content, &lv_font_montserrat_16, lv_color_hex(0x000000), "");
  lv_obj_set_width(s_air, 120);
  lv_label_set_long_mode(s_air, LV_LABEL_LONG_DOT);
  lv_obj_align(s_air, LV_ALIGN_TOP_LEFT, 0, 10);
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

void after_touch();

// By skin, the probe is checked when the therapy is about to start, not only
// when the wizard opened: without it the board would cut the heater and raise
// the alarm of the skin sensor at once.
bool skin_ready()
{
  if (s_wiz.target() != DispWizTarget::Skin || probe_valid()) {
    return true;
  }
  UiRoot_Toast(T(STR_SKIN_MODE_UNAVAILABLE), kToastLongMs);
  return false;
}

void skip_cb(lv_event_t *)
{
  if (!skin_ready()) {
    return;
  }
  s_wiz.skip();
  after_touch();
}

void apply_cb(lv_event_t *)
{
  if (!skin_ready()) {
    return;
  }
  s_wiz.apply();
  after_touch();
}

void back_cb(lv_event_t *)
{
  s_wiz.back();
  after_touch();
}

void new_baby_cb(lv_event_t *)
{
  s_wiz.newBaby();
  after_touch();
}

void pick_cb(lv_event_t *e)
{
  s_wiz.pickBaby(static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))),
                 wiz_in());
  after_touch();
}

void sex_cb(lv_event_t *e)
{
  s_wiz.pickSex(static_cast<uint8_t>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))));
  after_touch();
}

const char *typed()
{
  return s_ta != nullptr ? lv_textarea_get_text(s_ta) : "";
}

void name_cb(lv_event_t *)
{
  s_wiz.submitName(typed());
  after_touch();
}

void gest_cb(lv_event_t *)
{
  s_wiz.submitGest(typed(), wiz_in());
  after_touch();
}

void weight_cb(lv_event_t *)
{
  s_wiz.submitWeight(typed(), wiz_in());
  after_touch();
}

void no_weight_cb(lv_event_t *)
{
  s_wiz.noWeight(wiz_in());
  after_touch();
}

void age_cb(lv_event_t *)
{
  s_wiz.submitAge(typed(), wiz_in());
  after_touch();
}

void build_loading(const char *title)
{
  set_card(false);
  heading(title);
}

void build_choose()
{
  set_card(false);
  heading(T(STR_NEW_OR_EXISTING));
  const DispProfileList &list = s_wiz.list();
  char text[96], gest[24], weight[16];
  for (int i = 0; i < list.n; i++) {
    const DispBabyActive &b = list.b[i];
    lv_obj_t *row = lv_btn_create(s_card.content);
    lv_obj_set_size(row, 560, 60);
    lv_obj_align(row, LV_ALIGN_TOP_MID, 0, 60 + i * 70);
    lv_obj_set_style_radius(row, 8, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(row, 0, LV_PART_MAIN);
    lv_obj_set_style_bg_color(row, lv_color_hex(0xE3F0FF), LV_PART_MAIN);
    lv_obj_set_style_bg_color(row, lv_color_hex(0xBBD9F7), LV_STATE_PRESSED);
    lv_obj_set_style_border_width(row, 2, LV_PART_MAIN);
    lv_obj_set_style_border_color(row, blue(), LV_PART_MAIN);
    lv_obj_add_event_cb(row, pick_cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(intptr_t(i)));
    snprintf(gest, sizeof(gest), T(STR_PATIENT_GEST_ONLY_FMT), static_cast<unsigned>(b.gest_weeks));
    if (b.weight_g > 0) {
      snprintf(weight, sizeof(weight), "%u g", static_cast<unsigned>(b.weight_g));
    } else {
      snprintf(weight, sizeof(weight), "%s", theme::kNoData);
    }
    snprintf(text, sizeof(text), "%s  -  %s  -  %s", b.name, gest, weight);
    lv_obj_t *l = label(row, &lv_font_montserrat_20, ink(), text);
    lv_obj_set_width(l, 540);
    lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_center(l);
  }
  lv_obj_t *skip = button(s_card.content, 180, 56, amber(), T(STR_SKIP_UC), skip_cb);
  lv_obj_align(skip, LV_ALIGN_BOTTOM_LEFT, 10, -10);
  lv_obj_t *nb = button(s_card.content, 300, 56, blue(), T(STR_NEW_BABY_UC), new_baby_cb);
  lv_obj_align(nb, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
}

// A keypad step: title, field, hint, and the three buttons of the current
// display (left, SKIP, CONTINUE).
void build_keypad(const char *title, bool digits, const char *hint, const char *initial,
                  const char *left, lv_event_cb_t left_cb, lv_event_cb_t next_cb)
{
  set_card(true);
  heading(title);
  s_ta        = keypad(s_card.content, digits, initial);
  lv_obj_t *h = label(s_card.content, &lv_font_montserrat_16, lv_color_hex(0x666666), hint);
  lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 98);
  lv_obj_t *l = button(s_card.content, 150, 46, grey(), left, left_cb);
  lv_obj_align(l, LV_ALIGN_TOP_LEFT, 6, 126);
  lv_obj_t *m = button(s_card.content, 160, 46, amber(), T(STR_SKIP_UC), skip_cb);
  lv_obj_align(m, LV_ALIGN_TOP_MID, 0, 126);
  lv_obj_t *r = button(s_card.content, 190, 46, green(), T(STR_CONTINUE_UC), next_cb);
  lv_obj_align(r, LV_ALIGN_TOP_RIGHT, -6, 126);
}

void build_sex()
{
  set_card(false);
  heading(T(STR_BABY_SEX));
  sexRow(s_card.content, sex_cb);
  lv_obj_t *back = button(s_card.content, 150, 56, grey(), T(STR_BACK_UC), back_cb);
  lv_obj_align(back, LV_ALIGN_BOTTOM_LEFT, 10, -10);
  lv_obj_t *skip = button(s_card.content, 180, 56, amber(), T(STR_SKIP_UC), skip_cb);
  lv_obj_align(skip, LV_ALIGN_BOTTOM_RIGHT, -10, -10);
}

// The blue box of the summary: the set point in large figures, what it is,
// and below that the range it comes from when there is one.
void summary_panel(int y, int h, int tenths, const char *caption, const char *range)
{
  lv_obj_t *p = lv_obj_create(s_card.content);
  lv_obj_set_size(p, 620, h);
  lv_obj_align(p, LV_ALIGN_TOP_MID, 0, y);
  lv_obj_set_style_radius(p, 10, LV_PART_MAIN);
  lv_obj_set_style_bg_color(p, lv_color_hex(0xE3F0FF), LV_PART_MAIN);
  lv_obj_set_style_border_width(p, 2, LV_PART_MAIN);
  lv_obj_set_style_border_color(p, blue(), LV_PART_MAIN);
  lv_obj_set_style_pad_all(p, 0, LV_PART_MAIN);
  lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
  char text[16];
  snprintf(text, sizeof(text), "%d.%d C", tenths / 10, tenths % 10);
  lv_obj_t *v = label(p, &lv_font_montserrat_48, blue(), text);
  lv_obj_align(v, LV_ALIGN_LEFT_MID, 12, 0);
  lv_obj_t *t = label(p, &lv_font_montserrat_16, ink(), caption);
  lv_obj_align(t, LV_ALIGN_RIGHT_MID, -12, range != nullptr ? -14 : 0);
  if (range != nullptr) {
    lv_obj_t *r = label(p, &lv_font_montserrat_16, ink(), range);
    lv_obj_align(r, LV_ALIGN_RIGHT_MID, -12, 14);
  }
}

void build_summary()
{
  set_card(true);
  heading(T(STR_SUMMARY));
  // Where the skin probe goes, whenever one is plugged in (also by air: the
  // skin temperature is shown in every mode).
  const bool probe =
      state_live() && s_frame->snap->state.skinProbeState != SKIN_PROBE_NOT_CONNECTED;
  int y = 44;
  if (probe) {
    lv_obj_t *img = lv_img_create(s_card.content);
    lv_img_set_src(img, &ui_img_baby_place_sensor_png);
    lv_obj_align(img, LV_ALIGN_TOP_MID, 0, 40);
    lv_obj_t *cap =
        label(s_card.content, &lv_font_montserrat_16, lv_color_hex(0x666666), T(STR_PLACE_SKIN_SENSOR));
    lv_obj_align(cap, LV_ALIGN_TOP_MID, 0, 274);
    y = 296;
  }
  // The figure is always the set point APPLY will order. By skin that is the
  // fixed skin set point, whatever the range: the board proposes an air
  // temperature, and showing it here would promise a regulation APPLY does
  // not start. The current display shows the air proposal in both modes.
  if (s_wiz.target() == DispWizTarget::Skin) {
    summary_panel(y, probe ? 86 : 200, kDispSkinFixedTenths, T(STR_SKIN_SETPOINT_FIXED), nullptr);
  } else if (s_wiz.hasRange()) {
    char text[64];
    snprintf(text, sizeof(text), T(STR_RANGE_FMT), s_wiz.range().lo_tenths / 10.0,
             s_wiz.range().hi_tenths / 10.0);
    // The proposal of the board put on the 0.2 grid of the display, never
    // below 30.0 (disp_wizard.h).
    summary_panel(y, probe ? 86 : 200, s_wiz.proposalTenths(), T(STR_PROPOSED_AIR_TEMP), text);
  } else {
    lv_obj_t *t = label(s_card.content, &lv_font_montserrat_16, lv_color_hex(0x000000),
                        T(STR_NO_RANGE_AIR_MANUAL));
    lv_obj_set_width(t, 700);
    lv_label_set_long_mode(t, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
    lv_obj_align(t, LV_ALIGN_TOP_MID, 0, y + 10);
  }
  lv_obj_t *c = button(s_card.content, 180, 48, grey(), T(STR_CANCEL_UC), close_cb);
  lv_obj_align(c, LV_ALIGN_BOTTOM_LEFT, 0, 0);
  lv_obj_t *s = button(s_card.content, 160, 48, amber(), T(STR_SKIP_UC), skip_cb);
  lv_obj_align(s, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_t *a = button(s_card.content, 180, 48, green(), T(STR_APPLY_UC), apply_cb);
  lv_obj_align(a, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

void rebuild()
{
  lv_obj_clean(s_card.content);
  s_ta    = nullptr;
  s_air   = nullptr;
  s_drawn = s_wiz.step();
  char init[12] = "";
  char hint[24];
  switch (s_drawn) {
  case Step::Closed:
    return;
  case Step::LoadingList:
    build_loading(T(STR_LOADING_BABIES));
    break;
  case Step::WaitNewAck:
  case Step::WaitSelectAck:
  case Step::WaitRange:
  case Step::WaitRangeAge:
    build_loading(T(STR_LOADING));
    break;
  case Step::Choose:
    build_choose();
    break;
  case Step::Name:
    build_keypad(T(STR_BABY_NAME), false, T(STR_LETTERS_ONLY), s_wiz.name(), T(STR_BACK_UC),
                 back_cb, name_cb);
    break;
  case Step::Sex:
    build_sex();
    break;
  case Step::Gest:
    if (s_wiz.gestWeeks() != 0) {
      snprintf(init, sizeof(init), "%u", s_wiz.gestWeeks());
    }
    snprintf(hint, sizeof(hint), "%u - %u", kDispGestWeeksMin, kDispGestWeeksMax);
    build_keypad(T(STR_GEST_AGE_WEEKS), true, hint, init, T(STR_BACK_UC), back_cb, gest_cb);
    break;
  case Step::Weight:
    snprintf(hint, sizeof(hint), "%u - %u g", kDispWeightGMin, kDispWeightGMax);
    build_keypad(T(STR_CURRENT_WEIGHT_G), true, hint, "", T(STR_NO_WEIGHT_UC), no_weight_cb,
                 weight_cb);
    break;
  case Step::Age:
    snprintf(hint, sizeof(hint), "0 - %u", kDispAgeDaysMax);
    build_keypad(T(STR_AGE_IN_DAYS), true, hint, "", T(STR_BACK_UC), back_cb, age_cb);
    break;
  case Step::Summary:
    build_summary();
    break;
  }
  refresh_air();
}

void value_between(unsigned lo, unsigned hi)
{
  char t[64];
  snprintf(t, sizeof(t), T(STR_VALUE_BETWEEN_FMT), lo, hi);
  UiRoot_Toast(t, kToastShortMs);
}

void show_note(Note n)
{
  switch (n) {
  case Note::None:
    break;
  case Note::NoBoard:
  case Note::ListFailed:
    UiRoot_Toast(T(STR_NO_BOARD_RESPONSE), kToastMs);
    break;
  case Note::Refused:
    UiRoot_Toast(T(STR_OPERATION_REFUSED), kToastMs);
    break;
  case Note::ThreeActive:
    UiRoot_Toast(T(STR_THREE_ACTIVE_DISCHARGE_FIRST), kToastMs);
    break;
  case Note::EnterName:
    UiRoot_Toast(T(STR_ENTER_A_NAME), kToastShortMs);
    break;
  case Note::GestRange:
    value_between(kDispGestWeeksMin, kDispGestWeeksMax);
    break;
  case Note::WeightRange:
    value_between(kDispWeightGMin, kDispWeightGMax);
    break;
  case Note::AgeRange:
    value_between(0, kDispAgeDaysMax);
    break;
  }
}

void hide()
{
  lv_obj_clean(s_card.content);
  s_ta    = nullptr;
  s_air   = nullptr;
  s_drawn = Step::Closed;
  lv_obj_add_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

// After every touch and every refresh: orders out, notices shown, the step
// drawn, and the therapy switched on when the wizard is done.
void after_touch()
{
  flush_orders();
  show_note(s_wiz.takeNote());
  if (s_wiz.end() != DispWizard::End::None) {
    const bool start    = s_wiz.end() == DispWizard::End::Start;
    const bool proposed = s_wiz.proposed();
    if (start && s_wiz.identified()) {
      // What the headings will show while this baby is in charge.
      BabyIdentity_Note(s_wiz.seq(), s_wiz.name(), s_wiz.gestWeeks());
      if (s_wiz.ageAnswered()) {
        BabyIdentity_NoteAge(s_wiz.seq(), s_wiz.ageDays());
      }
    }
    hide();
    if (start) {
      start_therapy(proposed);
    }
    s_wiz.acknowledgeEnd();
    return;
  }
  if (s_wiz.step() != s_drawn) {
    rebuild();
  }
}

} // namespace

void BabyWizard_Create(lv_obj_t *screen)
{
  s_card = cardCreate(screen);
  set_card(false);
}

void BabyWizard_TurnOn(const BabyWizardStart &start)
{
  if (s_wiz.isOpen() || !state_live()) {
    return;
  }
  s_start = start;
  const uint32_t live = dispLiveBaby(s_frame->snap->state);
  const bool identity_only =
      start.target == DispWizTarget::Humidity || start.target == DispWizTarget::Phototherapy;
  if (live != 0 && identity_only) {
    // A baby is in charge already: nothing to ask, and nothing to tell the
    // board (the baby in charge is never replaced while a therapy runs).
    start_therapy(false);
    return;
  }
  if (high_alarm()) {
    // A HIGH alarm takes the screen: no wizard. The therapy starts for whoever
    // is in charge, or for nobody, which the board is told (the current
    // display opens the wizard and closes it at once, so that with such an
    // alarm the humidity and the phototherapy cannot be switched on).
    if (live == 0) {
      char line[DispWizard::kLineMax];
      if (dispBuildProfileSelect(line, sizeof(line), 0) > 0) {
        Communication_SendProfileOrder(line);
      }
    }
    start_therapy(false);
    return;
  }
  // The alarm list is on the top layer and would cover the card.
  AlarmLayer_CloseList();
  s_wiz.open(start.target, live, wiz_in());
  lv_obj_clear_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_card.overlay);
  flush_orders();
  rebuild();
}

void BabyWizard_Close(void)
{
  if (!s_wiz.isOpen()) {
    return;
  }
  s_wiz.cancel();
  after_touch();
}

bool BabyWizard_IsOpen(void)
{
  return s_wiz.isOpen();
}

int BabyWizard_Step(void)
{
  return static_cast<int>(s_wiz.step());
}

void BabyWizard_Refresh(const UiFrame &frame)
{
  s_frame_copy = frame;
  s_frame      = &s_frame_copy;
  if (!s_wiz.isOpen()) {
    return;
  }
  // A HIGH alarm takes the screen (as the current one): closed as with the X.
  if (high_alarm()) {
    BabyWizard_Close();
    return;
  }
  static DispProfileList list; // names: not on the stack of the task
  DispProfileRange range{};
  Communication_ProfileList(&list);
  Communication_ProfileRange(&range);
  s_wiz.poll(wiz_in(), list, range);
  after_touch();
  refresh_air();
}
