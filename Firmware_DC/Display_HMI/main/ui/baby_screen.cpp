#include "ui/baby_screen.h"

#include <cstdio>
#include <cstring>

#include "alarm_ids.h"
#include "disp_profile.h"
#include "lvgl.h"

#include "protocol/CommTask.h"
#include "ui/alarm_layer.h"
#include "ui/theme.h"

namespace {

// --- Times (current display, BabyHistory.cpp) ---------------------------------
constexpr uint32_t kListWaitMs    = 2000; // PROFILE_LIST / HISTORY, one retry
constexpr uint32_t kAckWaitMs     = 3000; // PROFILE_NEW, no retry (a resend makes two)
constexpr uint32_t kRangeWaitMs   = 3000; // PROFILE_RANGE after a weight
constexpr uint32_t kSelectWaitMs  = 3000; // the reselection after registering
constexpr uint32_t kDischargeMs   = 2000; // PROFILE_DISCHARGE, no retry
constexpr uint32_t kChartWaitMs   = 2000; // WEIGHT_HISTORY, one retry
constexpr uint32_t kToastMs       = 3000;
constexpr uint32_t kToastRangeMs  = 2500;

// --- Sizes and colours (current display) --------------------------------------
constexpr int kCardW = 660, kCardH = 430;      // list and chart
constexpr int kCardBigW = 780, kCardBigH = 460; // keypad steps
inline lv_color_t blue() { return lv_color_hex(0x0075EE); }
inline lv_color_t amber() { return lv_color_hex(0xE08800); }
inline lv_color_t green() { return lv_color_hex(0x00AA00); }
inline lv_color_t grey() { return lv_color_hex(0x888888); }
inline lv_color_t red() { return lv_color_hex(0xAA3333); }
inline lv_color_t ink() { return lv_color_hex(0x0B2E4F); }

enum class St : uint8_t {
  Closed,
  LoadingList,    // PROFILE_LIST_REQ sent
  LoadingHistory, // PROFILE_HISTORY_REQ sent
  Showing,
  NewName,
  NewSex,
  NewGest,
  NewWeight,
  WaitNewAck,
  WaitRange,
  WaitSelect,
  WaitDischarge,
  LoadingChart,
  ShowingChart,
};

St s_st = St::Closed;
// Copy of the last refresh (its snapshot is static in ui_root, so the
// pointer inside stays valid); event callbacks read it between refreshes.
UiFrame s_frame_copy = {};
const UiFrame *s_frame = nullptr;

// What the board said, and whether it said it.
DispProfileList s_list = {};
bool s_list_from_board = false;
DispProfileHistory s_hist = {};
uint32_t s_page = 0;
DispWeightHistory s_weight = {};
uint32_t s_chart_seq = 0;
char s_chart_name[kDispBabyNameLen] = {};

// The new baby being typed.
char s_new_name[kDispBabyNameLen] = {};
uint8_t s_new_sex = kDispSexNotRecorded;
unsigned s_new_gest = 0;
unsigned s_new_weight = 0;
uint32_t s_new_seq = 0;

// Waiting for an answer: the counts when the order went, and until when.
DispProfileReplies s_base = {};
uint32_t s_deadline = 0;
int s_retries = 0;

// Widgets.
lv_obj_t *s_overlay = nullptr;
lv_obj_t *s_card = nullptr;
lv_obj_t *s_content = nullptr;
lv_obj_t *s_air = nullptr;
lv_obj_t *s_toast = nullptr;
uint32_t s_toast_until = 0;
lv_obj_t *s_ta = nullptr;        // text field of a keypad step
lv_obj_t *s_discharge = nullptr; // discharge panel over the list
uint32_t s_discharge_seq = 0;

bool due(uint32_t now, uint32_t deadline)
{
  return static_cast<int32_t>(now - deadline) >= 0;
}

uint32_t now_ms()
{
  return UiRoot_NowMs();
}

const char *T(ui_str_id_t id)
{
  return UiRoot_Text(id);
}

bool link_ok()
{
  return s_frame != nullptr && s_frame->snap->alive && s_frame->snap->state_known;
}

// --- Orders -----------------------------------------------------------------

bool send(int (*build)(char *, size_t), uint32_t wait_ms, int retries)
{
  char line[64];
  if (build(line, sizeof(line)) == 0) {
    return false;
  }
  Communication_ProfileReplies(&s_base);
  s_deadline = now_ms() + wait_ms;
  s_retries  = retries;
  return Communication_SendProfileOrder(line);
}

bool send_line(const char *line, uint32_t wait_ms, int retries)
{
  Communication_ProfileReplies(&s_base);
  s_deadline = now_ms() + wait_ms;
  s_retries  = retries;
  return Communication_SendProfileOrder(line);
}

void ask_list();
void ask_history();
void rebuild();

// --- Small widgets ----------------------------------------------------------

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text)
{
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, LV_PART_MAIN);
  lv_obj_set_style_text_color(l, color, LV_PART_MAIN);
  lv_label_set_text(l, text);
  return l;
}

lv_obj_t *button(lv_obj_t *parent, int w, int h, lv_color_t color, const char *text,
                 lv_event_cb_t cb, void *user = nullptr, const lv_font_t *font = &lv_font_montserrat_16)
{
  lv_obj_t *b = lv_btn_create(parent);
  lv_obj_set_size(b, w, h);
  lv_obj_set_style_radius(b, 8, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(b, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_color(b, color, LV_PART_MAIN);
  lv_obj_t *l = label(b, font, lv_color_hex(0xFFFFFF), text);
  lv_obj_center(l);
  if (cb != nullptr) {
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, user);
  }
  return b;
}

void toast(const char *text, uint32_t ms = kToastMs)
{
  lv_label_set_text(s_toast, text);
  lv_obj_clear_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_toast);
  s_toast_until = now_ms() + ms;
}

void set_card(bool big)
{
  lv_obj_set_size(s_card, big ? kCardBigW : kCardW, big ? kCardBigH : kCardH);
  lv_obj_set_size(s_content, (big ? kCardBigW : kCardW) - 20, (big ? kCardBigH : kCardH) - 20);
}

void close_cb(lv_event_t *)
{
  BabyScreen_Close();
}

// Heading of every view: title, air temperature on the left, X on the right.
void heading(const char *title)
{
  lv_obj_t *t = label(s_content, &lv_font_montserrat_20, lv_color_hex(0x000000), title);
  lv_obj_set_width(t, 360);
  lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_align(t, LV_ALIGN_TOP_MID, 0, 6);
  lv_obj_t *x = button(s_content, 44, 44, red(), LV_SYMBOL_CLOSE, close_cb);
  lv_obj_align(x, LV_ALIGN_TOP_RIGHT, 0, 0);
  // The air temperature, refreshed by BabyScreen_Refresh.
  s_air = label(s_content, &lv_font_montserrat_16, lv_color_hex(0x000000), "");
  lv_obj_set_width(s_air, 130);
  lv_label_set_long_mode(s_air, LV_LABEL_LONG_DOT);
  lv_obj_align(s_air, LV_ALIGN_TOP_LEFT, 0, 10);
}

void refresh_air()
{
  if (s_air == nullptr || s_frame == nullptr) {
    return;
  }
  char text[32];
  const DispLinkSnapshot &snap = *s_frame->snap;
  if (s_frame->tel_live && snap.tel.air_valid) {
    snprintf(text, sizeof(text), "%s %.1f\xC2\xB0" "C", T(STR_AIR),
             static_cast<double>(snap.tel.air_c));
  } else {
    snprintf(text, sizeof(text), "%s %s", T(STR_AIR), theme::kNoData);
  }
  uiSetText(s_air, text);
}

// --- Texts ------------------------------------------------------------------

const char *outcome_text(uint8_t oc)
{
  switch (oc) {
  case kDispOutcomeSurvived: return T(STR_OUTCOME_SURVIVED);
  case kDispOutcomeDeceased: return T(STR_OUTCOME_DIED);
  case kDispOutcomeTransferred: return T(STR_OUTCOME_TRANSFER);
  default: return T(STR_OUTCOME_UNKNOWN);
  }
}

const char *cause_text(uint8_t c)
{
  switch (c) {
  case 1: return T(STR_CAUSE_PREMATURITY);
  case 2: return T(STR_CAUSE_ASPHYXIA);
  case 3: return T(STR_CAUSE_SEPSIS);
  case 4: return T(STR_CAUSE_MALFORMATION);
  case 5: return T(STR_CAUSE_HYPOTHERMIA);
  case 6: return T(STR_CAUSE_OTHER);
  default: return T(STR_CAUSE_UNKNOWN_F);
  }
}

int32_t tz_offset_s()
{
  // Local time when the board said its zone, else UTC (as the current one).
  if (s_frame != nullptr && s_frame->snap->clock.time_known) {
    return s_frame->snap->clock.board_time.tz_quarters * 900;
  }
  return 0;
}

// --- List -------------------------------------------------------------------

void card_label(lv_obj_t *card, const char *text, int width)
{
  lv_obj_t *l = label(card, &lv_font_montserrat_20, ink(), text);
  lv_obj_set_width(l, width);
  lv_label_set_long_mode(l, LV_LABEL_LONG_DOT);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 4, 0);
  lv_obj_add_flag(l, LV_OBJ_FLAG_EVENT_BUBBLE);
}

lv_obj_t *row_card(lv_obj_t *parent, lv_color_t bg, lv_color_t border)
{
  lv_obj_t *c = lv_btn_create(parent);
  lv_obj_set_size(c, 600, 100);
  lv_obj_set_style_radius(c, 8, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(c, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_color(c, bg, LV_PART_MAIN);
  lv_obj_set_style_bg_color(c, lv_color_hex(0xBBD9F7), LV_STATE_PRESSED);
  lv_obj_set_style_border_width(c, 2, LV_PART_MAIN);
  lv_obj_set_style_border_color(c, border, LV_PART_MAIN);
  return c;
}

void open_chart(uint32_t seq, const char *name)
{
  s_chart_seq = seq;
  snprintf(s_chart_name, sizeof(s_chart_name), "%s", name);
  s_weight = DispWeightHistory{};
  char line[64];
  if (dispBuildWeightHistoryReq(line, sizeof(line), seq) > 0) {
    send_line(line, kChartWaitMs, 1);
  }
  s_st = St::LoadingChart;
  rebuild();
}

void active_tap_cb(lv_event_t *e)
{
  const int i = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  if (i >= 0 && i < s_list.n) {
    open_chart(s_list.b[i].seq, s_list.b[i].name);
  }
}

void archived_tap_cb(lv_event_t *e)
{
  const int i = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  if (i >= 0 && i < s_hist.n) {
    open_chart(s_hist.b[i].seq, s_hist.b[i].name);
  }
}

void open_discharge(uint32_t seq);

void discharge_btn_cb(lv_event_t *e)
{
  const int i = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  if (i >= 0 && i < s_list.n) {
    open_discharge(s_list.b[i].seq);
  }
}

void new_baby_cb(lv_event_t *)
{
  if (!s_list_from_board || !link_ok()) {
    toast(T(STR_NO_BOARD_RESPONSE));
    return;
  }
  if (s_list.n >= kDispBabyActiveMax) {
    toast(T(STR_THREE_ACTIVE_DISCHARGE_FIRST));
    return;
  }
  s_new_name[0] = '\0';
  s_new_sex     = kDispSexNotRecorded;
  s_new_gest    = 0;
  s_new_weight  = 0;
  s_st          = St::NewName;
  rebuild();
}

void page_cb(lv_event_t *e)
{
  const int dir = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  const uint32_t pages = (s_hist.total + kDispBabyHistoryPage - 1) / kDispBabyHistoryPage;
  if (dir < 0 && s_page > 0) {
    s_page--;
  } else if (dir > 0 && s_page + 1 < pages) {
    s_page++;
  } else {
    return;
  }
  ask_history();
}

void build_list()
{
  set_card(false);
  heading(T(STR_BABIES));
  lv_obj_t *body = lv_obj_create(s_content);
  lv_obj_remove_style_all(body);
  lv_obj_set_size(body, 620, 340);
  lv_obj_align(body, LV_ALIGN_TOP_MID, 0, 44);
  lv_obj_set_flex_flow(body, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(body, 8, LV_PART_MAIN);
  lv_obj_add_flag(body, LV_OBJ_FLAG_SCROLLABLE);

  label(body, &lv_font_montserrat_16, lv_color_hex(0x000000), T(STR_ACTIVE_M));
  if (s_list.n == 0) {
    label(body, &lv_font_montserrat_16, grey(), T(STR_NO_ACTIVE_BABIES));
  }
  char buf[224], w[16], ph[16], th[16], hu[16];
  for (int i = 0; i < s_list.n; i++) {
    const DispBabyActive &b = s_list.b[i];
    lv_obj_t *card = row_card(body, lv_color_hex(0xE3F0FF), blue());
    lv_obj_add_event_cb(card, active_tap_cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(intptr_t(i)));
    if (b.weight_g > 0) {
      snprintf(w, sizeof(w), "%u g", static_cast<unsigned>(b.weight_g));
    } else {
      snprintf(w, sizeof(w), "--");
    }
    dispFmtMinutes(b.photo_min, ph, sizeof(ph));
    dispFmtMinutes(b.thermo_min, th, sizeof(th));
    dispFmtMinutes(b.hum_min, hu, sizeof(hu));
    snprintf(buf, sizeof(buf), T(STR_BABY_ROW_ACTIVE_FMT), b.name,
             static_cast<unsigned>(b.gest_weeks), w, static_cast<unsigned>(b.kangaroo), ph, th, hu);
    card_label(card, buf, 420);
    lv_obj_t *dis = button(card, 150, 44, amber(), T(STR_DISCHARGE_UC), discharge_btn_cb,
                           reinterpret_cast<void *>(intptr_t(i)));
    lv_obj_align(dis, LV_ALIGN_RIGHT_MID, -4, 0);
  }

  lv_obj_t *nrow = lv_obj_create(body);
  lv_obj_remove_style_all(nrow);
  lv_obj_set_size(nrow, 600, 50);
  lv_obj_t *nb = button(nrow, 300, 50, blue(), T(STR_NEW_BABY_UC), new_baby_cb);
  lv_obj_center(nb);

  char hist[48];
  snprintf(hist, sizeof(hist), "%s (%lu)", T(STR_HISTORY), static_cast<unsigned long>(s_hist.total));
  label(body, &lv_font_montserrat_16, lv_color_hex(0x000000), hist);
  if (s_hist.n == 0) {
    label(body, &lv_font_montserrat_16, grey(), T(STR_NO_BABIES_DISCHARGED));
  }
  char date[16], oc[64];
  for (int i = 0; i < s_hist.n; i++) {
    const DispBabyArchived &b = s_hist.b[i];
    lv_obj_t *card = row_card(body, lv_color_hex(0xEDF3F9), lv_color_hex(0xB8C7D4));
    lv_obj_add_event_cb(card, archived_tap_cb, LV_EVENT_CLICKED,
                        reinterpret_cast<void *>(intptr_t(i)));
    dispFmtDate(b.discharge_epoch, tz_offset_s(), date, sizeof(date));
    if (b.outcome == kDispOutcomeDeceased) {
      snprintf(oc, sizeof(oc), "%s (%s)", outcome_text(b.outcome), cause_text(b.cause));
    } else {
      snprintf(oc, sizeof(oc), "%s", outcome_text(b.outcome));
    }
    dispFmtMinutes(b.photo_min, ph, sizeof(ph));
    dispFmtMinutes(b.thermo_min, th, sizeof(th));
    dispFmtMinutes(b.hum_min, hu, sizeof(hu));
    snprintf(buf, sizeof(buf), T(STR_BABY_ROW_ARCHIVED_FMT), b.name,
             static_cast<unsigned>(b.gest_weeks), oc, date, static_cast<unsigned>(b.kangaroo), ph,
             th, hu);
    card_label(card, buf, 580);
  }

  const uint32_t pages = (s_hist.total + kDispBabyHistoryPage - 1) / kDispBabyHistoryPage;
  if (pages > 1) {
    lv_obj_t *pr = lv_obj_create(body);
    lv_obj_remove_style_all(pr);
    lv_obj_set_size(pr, 600, 52);
    const bool prev = s_page > 0, next = s_page + 1 < pages;
    lv_obj_t *p = button(pr, 90, 44, prev ? blue() : lv_color_hex(0xAAAAAA), "<", page_cb,
                         reinterpret_cast<void *>(intptr_t(-1)));
    lv_obj_align(p, LV_ALIGN_LEFT_MID, 0, 0);
    lv_obj_t *n = button(pr, 90, 44, next ? blue() : lv_color_hex(0xAAAAAA), ">", page_cb,
                         reinterpret_cast<void *>(intptr_t(1)));
    lv_obj_align(n, LV_ALIGN_RIGHT_MID, 0, 0);
    if (!prev) {
      lv_obj_clear_flag(p, LV_OBJ_FLAG_CLICKABLE);
    }
    if (!next) {
      lv_obj_clear_flag(n, LV_OBJ_FLAG_CLICKABLE);
    }
    char pl[24];
    snprintf(pl, sizeof(pl), "%lu / %lu", static_cast<unsigned long>(s_page + 1),
             static_cast<unsigned long>(pages));
    lv_obj_center(label(pr, &lv_font_montserrat_16, lv_color_hex(0x000000), pl));
  }
}

void build_loading()
{
  set_card(false);
  heading(T(STR_LOADING));
}

// --- Discharge ----------------------------------------------------------------

void discharge_close()
{
  if (s_discharge != nullptr) {
    lv_obj_del(s_discharge);
    s_discharge = nullptr;
  }
}

void discharge_cancel_cb(lv_event_t *)
{
  discharge_close();
}

void discharge_send(uint8_t outcome, uint8_t cause)
{
  discharge_close();
  char line[64];
  if (dispBuildProfileDischarge(line, sizeof(line), s_discharge_seq, outcome, cause) == 0) {
    return;
  }
  send_line(line, kDischargeMs, 0);
  s_st = St::WaitDischarge;
}

void cause_cb(lv_event_t *e)
{
  discharge_send(kDispOutcomeDeceased,
                 static_cast<uint8_t>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))));
}

lv_obj_t *discharge_panel(int h, const char *title)
{
  discharge_close();
  s_discharge = lv_obj_create(s_card);
  lv_obj_set_size(s_discharge, 440, h); // the air of the heading stays clear
  lv_obj_center(s_discharge);
  lv_obj_set_style_radius(s_discharge, 12, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_discharge, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_set_style_border_width(s_discharge, 2, LV_PART_MAIN);
  lv_obj_set_style_border_color(s_discharge, lv_color_hex(0xB8C7D4), LV_PART_MAIN);
  lv_obj_set_flex_flow(s_discharge, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(s_discharge, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_all(s_discharge, 12, LV_PART_MAIN);
  lv_obj_set_style_pad_row(s_discharge, 8, LV_PART_MAIN);
  label(s_discharge, &lv_font_montserrat_16, lv_color_hex(0x000000), title);
  return s_discharge;
}

void outcome_cb(lv_event_t *e)
{
  const uint8_t oc = static_cast<uint8_t>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  if (oc != kDispOutcomeDeceased) {
    discharge_send(oc, 0);
    return;
  }
  lv_obj_t *p = discharge_panel(400, T(STR_CAUSE_OF_DEATH));
  static const ui_str_id_t kCause[6] = {STR_CAUSE_PREMATURITY_UC, STR_CAUSE_ASPHYXIA_UC,
                                        STR_CAUSE_SEPSIS_UC,      STR_CAUSE_MALFORMATION_UC,
                                        STR_CAUSE_HYPOTHERMIA_UC, STR_CAUSE_OTHER_UC};
  for (int i = 0; i < 6; i++) {
    button(p, 300, 40, blue(), T(kCause[i]), cause_cb, reinterpret_cast<void *>(intptr_t(i + 1)));
  }
  button(p, 160, 44, grey(), T(STR_CANCEL_UC), discharge_cancel_cb);
}

void open_discharge(uint32_t seq)
{
  s_discharge_seq = seq;
  lv_obj_t *p     = discharge_panel(360, T(STR_DISCHARGE_OUTCOME));
  struct Item {
    ui_str_id_t text;
    uint8_t code;
  };
  static const Item kItems[4] = {{STR_OUTCOME_SURVIVED_UC, kDispOutcomeSurvived},
                                 {STR_OUTCOME_DIED_UC, kDispOutcomeDeceased},
                                 {STR_OUTCOME_TRANSFER_UC, kDispOutcomeTransferred},
                                 {STR_OUTCOME_UNKNOWN_UC, kDispOutcomeUnknown}};
  for (const Item &it : kItems) {
    button(p, 300, 46, blue(), T(it.text), outcome_cb, reinterpret_cast<void *>(intptr_t(it.code)));
  }
  button(p, 160, 44, grey(), T(STR_CANCEL_UC), discharge_cancel_cb);
}

// --- New baby: keypad steps -------------------------------------------------

const char *kLetters[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
                          "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
                          "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_BACKSPACE, "\n",
                          " ", ""};
const char *kDigits[] = {"1", "2", "3", "\n", "4", "5", "6", "\n", "7", "8", "9", "\n",
                         LV_SYMBOL_BACKSPACE, "0", ""};

void key_cb(lv_event_t *e)
{
  lv_obj_t *bm    = lv_event_get_target(e);
  const char *txt = lv_btnmatrix_get_btn_text(bm, lv_btnmatrix_get_selected_btn(bm));
  if (txt == nullptr || s_ta == nullptr) {
    return;
  }
  if (strcmp(txt, LV_SYMBOL_BACKSPACE) == 0) {
    lv_textarea_del_char(s_ta);
  } else {
    lv_textarea_add_text(s_ta, txt);
  }
}

void new_cancel_cb(lv_event_t *)
{
  s_st = St::Showing;
  rebuild();
}

// A keypad step: title, field, hint, buttons (left, optional middle, right).
void keypad_step(const char *title, bool digits, const char *hint, const char *initial,
                 const char *left, lv_event_cb_t left_cb, const char *mid, lv_event_cb_t mid_cb,
                 const char *right, lv_event_cb_t right_cb)
{
  set_card(true);
  heading(title);
  s_ta = lv_textarea_create(s_content);
  lv_textarea_set_one_line(s_ta, true);
  lv_textarea_set_max_length(s_ta, digits ? 5 : kDispBabyNameLen - 1);
  lv_textarea_set_placeholder_text(s_ta, "...");
  lv_obj_set_size(s_ta, digits ? 220 : 520, 52);
  lv_obj_set_style_text_font(s_ta, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_obj_set_style_text_align(s_ta, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_align(s_ta, LV_ALIGN_TOP_MID, 0, 40);
  lv_obj_clear_flag(s_ta, LV_OBJ_FLAG_CLICK_FOCUSABLE);
  lv_textarea_set_text(s_ta, initial);
  lv_obj_t *h = label(s_content, &lv_font_montserrat_16, lv_color_hex(0x666666), hint);
  lv_obj_align(h, LV_ALIGN_TOP_MID, 0, 98);

  lv_obj_t *l = button(s_content, 150, 46, grey(), left, left_cb);
  lv_obj_align(l, LV_ALIGN_TOP_LEFT, 20, 126);
  if (mid != nullptr) {
    lv_obj_t *m = button(s_content, 160, 46, amber(), mid, mid_cb);
    lv_obj_align(m, LV_ALIGN_TOP_MID, 0, 126);
  }
  lv_obj_t *r = button(s_content, 190, 46, green(), right, right_cb);
  lv_obj_align(r, LV_ALIGN_TOP_RIGHT, -20, 126);

  lv_obj_t *kb = lv_btnmatrix_create(s_content);
  lv_btnmatrix_set_map(kb, digits ? kDigits : kLetters);
  lv_obj_set_size(kb, digits ? 420 : 750, 250);
  lv_obj_set_style_text_font(kb, &lv_font_montserrat_20, LV_PART_ITEMS);
  lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, -4);
  lv_obj_add_event_cb(kb, key_cb, LV_EVENT_VALUE_CHANGED, nullptr);
}

void name_next_cb(lv_event_t *)
{
  if (!dispReadBabyName(lv_textarea_get_text(s_ta), s_new_name, sizeof(s_new_name))) {
    toast(T(STR_ENTER_A_NAME));
    return;
  }
  s_st = St::NewSex;
  rebuild();
}

void sex_cb(lv_event_t *e)
{
  s_new_sex = static_cast<uint8_t>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  s_st      = St::NewGest;
  rebuild();
}

void back_to_name_cb(lv_event_t *)
{
  s_st = St::NewName;
  rebuild();
}

void back_to_sex_cb(lv_event_t *)
{
  s_st = St::NewSex;
  rebuild();
}

void back_to_gest_cb(lv_event_t *)
{
  s_st = St::NewGest;
  rebuild();
}

void value_between(unsigned lo, unsigned hi)
{
  char t[64];
  snprintf(t, sizeof(t), T(STR_VALUE_BETWEEN_FMT), lo, hi);
  toast(t, kToastRangeMs);
}

void gest_next_cb(lv_event_t *)
{
  if (!dispReadNumber(lv_textarea_get_text(s_ta), kDispGestWeeksMin, kDispGestWeeksMax,
                      &s_new_gest)) {
    value_between(kDispGestWeeksMin, kDispGestWeeksMax);
    return;
  }
  s_st = St::NewWeight;
  rebuild();
}

void submit_new()
{
  if (!link_ok()) {
    toast(T(STR_NO_BOARD_RESPONSE));
    return; // stays on the weight step
  }
  char line[64];
  if (dispBuildProfileNew(line, sizeof(line), s_new_name, s_new_gest) == 0) {
    return;
  }
  send_line(line, kAckWaitMs, 0); // no retry: a resend makes two profiles
  s_st = St::WaitNewAck;
  rebuild();
}

void weight_register_cb(lv_event_t *)
{
  if (!dispReadNumber(lv_textarea_get_text(s_ta), kDispWeightGMin, kDispWeightGMax,
                      &s_new_weight)) {
    value_between(kDispWeightGMin, kDispWeightGMax);
    return;
  }
  submit_new();
}

void no_weight_cb(lv_event_t *)
{
  s_new_weight = 0;
  submit_new();
}

void build_sex()
{
  set_card(false);
  heading(T(STR_BABY_SEX));
  lv_obj_t *row = lv_obj_create(s_content);
  lv_obj_remove_style_all(row);
  lv_obj_set_size(row, 600, 110);
  lv_obj_align(row, LV_ALIGN_CENTER, 0, -20);
  lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER);
  struct Item {
    ui_str_id_t text;
    uint8_t code;
    uint32_t color;
  };
  static const Item kItems[3] = {{STR_SEX_MALE_UC, kDispSexBoy, 0x2F6FB0},
                                 {STR_SEX_FEMALE_UC, kDispSexGirl, 0x2F6FB0},
                                 {STR_SEX_UNKNOWN_UC, kDispSexNotRecorded, 0x888888}};
  for (const Item &it : kItems) {
    lv_obj_t *b = button(row, 190, 110, lv_color_hex(it.color), T(it.text), sex_cb,
                         reinterpret_cast<void *>(intptr_t(it.code)), &lv_font_montserrat_20);
    lv_obj_set_style_radius(b, 10, LV_PART_MAIN);
  }
  lv_obj_t *back = button(s_content, 150, 56, grey(), T(STR_BACK_UC), back_to_name_cb);
  lv_obj_align(back, LV_ALIGN_BOTTOM_LEFT, 0, 0);
}

// --- Weight chart -------------------------------------------------------------

void chart_back_cb(lv_event_t *)
{
  ask_list();
}

void build_chart()
{
  set_card(false);
  char title[64];
  snprintf(title, sizeof(title), "%s - %s", s_chart_name, T(STR_WEIGHT_EVOLUTION));
  heading(s_st == St::LoadingChart ? T(STR_LOADING) : title);
  // BACK where the current one has it (top left), the air below it.
  lv_obj_t *back = button(s_content, 120, 44, grey(), T(STR_BACK_UC), chart_back_cb);
  lv_obj_align(back, LV_ALIGN_TOP_LEFT, 0, 0);
  lv_obj_align(s_air, LV_ALIGN_TOP_LEFT, 0, 50);
  if (s_st == St::LoadingChart) {
    return;
  }
  DispWeightAxes ax{};
  if (s_weight.seq != s_chart_seq || !dispWeightAxes(s_weight, &ax)) {
    lv_obj_center(label(s_content, &lv_font_montserrat_20, grey(), T(STR_NO_WEIGHT_DATA)));
    return;
  }
  lv_obj_t *chart = lv_chart_create(s_content);
  // Room on the left for the gram labels, drawn outside the chart box.
  lv_obj_set_size(chart, 560, 286);
  lv_obj_align(chart, LV_ALIGN_TOP_RIGHT, -8, 80);
  lv_chart_set_type(chart, LV_CHART_TYPE_SCATTER);
  lv_obj_set_style_pad_left(chart, 34, LV_PART_MAIN);
  lv_obj_set_style_pad_bottom(chart, 55, LV_PART_MAIN);
  lv_obj_set_style_pad_top(chart, 10, LV_PART_MAIN);
  lv_obj_set_style_pad_right(chart, 10, LV_PART_MAIN);
  lv_chart_set_range(chart, LV_CHART_AXIS_PRIMARY_Y, ax.y_min, ax.y_max);
  lv_chart_set_range(chart, LV_CHART_AXIS_PRIMARY_X, 0, ax.x_max);
  lv_chart_set_point_count(chart, s_weight.n);
  lv_chart_set_axis_tick(chart, LV_CHART_AXIS_PRIMARY_Y, 6, 3, 5, 2, true, 60);
  lv_chart_set_axis_tick(chart, LV_CHART_AXIS_PRIMARY_X, 6, 3, ax.x_ticks, 1, true, 30);
  lv_chart_series_t *ser = lv_chart_add_series(chart, blue(), LV_CHART_AXIS_PRIMARY_Y);
  for (int i = 0; i < s_weight.n; i++) {
    const int x = ax.by_day ? s_weight.p[i].day : i;
    lv_chart_set_next_value2(chart, ser, x, s_weight.p[i].grams);
  }
  lv_obj_t *xl = label(s_content, &lv_font_montserrat_14, lv_color_hex(0x000000),
                       T(ax.by_day ? STR_DAY_OF_LIFE : STR_MEASUREMENT));
  lv_obj_align(xl, LV_ALIGN_BOTTOM_MID, 0, -4);
}

// --- Building and asking ------------------------------------------------------

void rebuild()
{
  discharge_close();
  lv_obj_clean(s_content);
  s_ta  = nullptr;
  s_air = nullptr;
  switch (s_st) {
  case St::Closed:
    return;
  case St::LoadingList:
  case St::LoadingHistory:
    build_loading();
    break;
  case St::Showing:
  case St::WaitDischarge:
  case St::WaitSelect:
    build_list();
    break;
  case St::NewName:
    keypad_step(T(STR_BABY_NAME), false, T(STR_LETTERS_ONLY), s_new_name, T(STR_BACK_UC),
                new_cancel_cb, nullptr, nullptr, T(STR_CONTINUE_UC), name_next_cb);
    break;
  case St::NewSex:
    build_sex();
    break;
  case St::NewGest: {
    char init[12] = "";
    if (s_new_gest != 0) {
      snprintf(init, sizeof(init), "%u", s_new_gest);
    }
    char hint[24];
    snprintf(hint, sizeof(hint), "%u - %u", kDispGestWeeksMin, kDispGestWeeksMax);
    keypad_step(T(STR_GEST_AGE_WEEKS), true, hint, init, T(STR_BACK_UC), back_to_sex_cb, nullptr,
                nullptr, T(STR_CONTINUE_UC), gest_next_cb);
    break;
  }
  case St::NewWeight:
  case St::WaitNewAck:
  case St::WaitRange: {
    char hint[24];
    snprintf(hint, sizeof(hint), "%u - %u g", kDispWeightGMin, kDispWeightGMax);
    keypad_step(T(STR_ADMISSION_WEIGHT_G), true, hint, "", T(STR_BACK_UC), back_to_gest_cb,
                T(STR_NO_WEIGHT_UC), no_weight_cb, T(STR_REGISTER_UC), weight_register_cb);
    break;
  }
  case St::LoadingChart:
  case St::ShowingChart:
    build_chart();
    break;
  }
  refresh_air();
}

void ask_list()
{
  s_st = St::LoadingList;
  rebuild();
  send(dispBuildProfileListReq, kListWaitMs, 1);
}

void ask_history()
{
  char line[64];
  if (dispBuildProfileHistoryReq(line, sizeof(line), s_page) > 0) {
    send_line(line, kListWaitMs, 1);
  }
  s_st = St::LoadingHistory;
  rebuild();
}

// After the profile exists: its sex, its weight, then the reselection.
void after_registered();

void registered_done()
{
  toast(T(STR_BABY_REGISTERED));
  ask_list();
}

void after_registered()
{
  // A therapy running for another baby: select that one again, so that the
  // board does not credit the next therapy to the newcomer (current display,
  // afterRegistered()). Who is in charge comes from the board (activeSeq).
  const uint32_t active = (s_frame != nullptr && s_frame->state_live)
                              ? s_frame->snap->state.activeSeq
                              : 0;
  if (active != 0 && active != s_new_seq) {
    char line[64];
    if (dispBuildProfileSelect(line, sizeof(line), active) > 0) {
      send_line(line, kSelectWaitMs, 0);
      s_st = St::WaitSelect;
      return;
    }
  }
  registered_done();
}

void on_new_ack(uint32_t seq)
{
  if (seq == 0) {
    toast(T(STR_REGISTER_REFUSED));
    ask_list();
    return;
  }
  s_new_seq = seq;
  char line[64];
  if (s_new_sex == kDispSexBoy || s_new_sex == kDispSexGirl) {
    // No answer to this one (the board sends none).
    if (dispBuildProfileSex(line, sizeof(line), seq, s_new_sex) > 0) {
      Communication_SendProfileOrder(line);
    }
  }
  if (s_new_weight > 0 && dispBuildProfileWeight(line, sizeof(line), seq, s_new_weight) > 0) {
    send_line(line, kRangeWaitMs, 0);
    s_st = St::WaitRange; // the range is the wizard's: dropped
    return;
  }
  after_registered();
}

// --- The machine, every refresh -------------------------------------------

void tick(uint32_t now)
{
  DispProfileReplies r{};
  Communication_ProfileReplies(&r);
  const bool timed_out = due(now, s_deadline);
  switch (s_st) {
  case St::LoadingList:
    if (r.list_seq != s_base.list_seq) {
      Communication_ProfileList(&s_list);
      s_list_from_board = true;
      s_page            = 0;
      ask_history();
    } else if (timed_out) {
      if (s_retries-- > 0) {
        send(dispBuildProfileListReq, kListWaitMs, s_retries);
      } else {
        s_list            = DispProfileList{};
        s_list_from_board = false;
        toast(T(STR_NO_BOARD_RESPONSE));
        s_page = 0;
        ask_history();
      }
    }
    break;
  case St::LoadingHistory:
    if (r.history_seq != s_base.history_seq) {
      Communication_ProfileHistory(&s_hist);
      s_st = St::Showing;
      rebuild();
    } else if (timed_out) {
      if (s_retries-- > 0) {
        char line[64];
        dispBuildProfileHistoryReq(line, sizeof(line), s_page);
        send_line(line, kListWaitMs, s_retries);
      } else {
        s_hist = DispProfileHistory{};
        toast(T(STR_COULD_NOT_FETCH_HISTORY));
        s_st = St::Showing;
        rebuild();
      }
    }
    break;
  case St::WaitNewAck:
    if (r.ack_seq != s_base.ack_seq) {
      on_new_ack(r.ack);
    } else if (timed_out) {
      // The list says whether the profile was made after all.
      toast(T(STR_NO_BOARD_RESPONSE));
      ask_list();
    }
    break;
  case St::WaitRange:
    if (r.range_seq != s_base.range_seq) {
      after_registered();
    } else if (timed_out) {
      toast(T(STR_NO_BOARD_RESPONSE));
      ask_list();
    }
    break;
  case St::WaitSelect:
    if (r.ack_seq != s_base.ack_seq || timed_out) {
      registered_done(); // registered either way (as the current one)
    }
    break;
  case St::WaitDischarge:
    if (r.ack_seq != s_base.ack_seq) {
      toast(T(r.ack != 0 ? STR_BABY_DISCHARGED : STR_DISCHARGE_REFUSED));
      ask_list();
    } else if (timed_out) {
      toast(T(STR_NO_BOARD_RESPONSE));
      ask_list();
    }
    break;
  case St::LoadingChart:
    if (r.weight_seq != s_base.weight_seq) {
      Communication_WeightHistory(&s_weight);
      s_st = St::ShowingChart;
      rebuild();
    } else if (timed_out) {
      if (s_retries-- > 0) {
        char line[64];
        dispBuildWeightHistoryReq(line, sizeof(line), s_chart_seq);
        send_line(line, kChartWaitMs, s_retries);
      } else {
        s_weight = DispWeightHistory{};
        s_st     = St::ShowingChart;
        rebuild();
      }
    }
    break;
  default:
    break;
  }
}

} // namespace

void BabyScreen_Create(lv_obj_t *screen)
{
  s_overlay = lv_obj_create(screen);
  lv_obj_remove_style_all(s_overlay);
  lv_obj_set_size(s_overlay, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(s_overlay, lv_color_hex(0x000000), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_overlay, LV_OPA_70, LV_PART_MAIN);
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);

  s_card = lv_obj_create(s_overlay);
  lv_obj_set_style_radius(s_card, 12, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_card, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_set_style_border_width(s_card, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_all(s_card, 0, LV_PART_MAIN);
  lv_obj_clear_flag(s_card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_center(s_card);

  s_content = lv_obj_create(s_card);
  lv_obj_remove_style_all(s_content);
  lv_obj_center(s_content);
  lv_obj_clear_flag(s_content, LV_OBJ_FLAG_SCROLLABLE);
  set_card(false);

  s_toast = lv_label_create(s_card);
  lv_obj_set_style_bg_color(s_toast, lv_color_hex(0x303030), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(s_toast, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_toast, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_set_style_text_font(s_toast, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_pad_all(s_toast, 10, LV_PART_MAIN);
  lv_obj_set_style_radius(s_toast, 8, LV_PART_MAIN);
  lv_obj_align(s_toast, LV_ALIGN_BOTTOM_MID, 0, -10);
  lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
}

void BabyScreen_Open(void)
{
  lv_obj_clear_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_overlay);
  ask_list();
}

void BabyScreen_Close(void)
{
  if (s_st == St::Closed) {
    return;
  }
  // An order already sent goes on at the board; its answer is ignored.
  s_st = St::Closed;
  rebuild();
  lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(s_overlay, LV_OBJ_FLAG_HIDDEN);
}

bool BabyScreen_IsOpen(void)
{
  return s_st != St::Closed;
}

void BabyScreen_Refresh(const UiFrame &frame)
{
  s_frame_copy = frame;
  s_frame      = &s_frame_copy;
  if (s_st == St::Closed) {
    return;
  }
  // A HIGH alarm takes the screen (as the current one).
  if (AlarmLayer_HighestPriority() >= ALARM_PRIORITY_HIGH) {
    BabyScreen_Close();
    return;
  }
  tick(frame.now_ms);
  if (!lv_obj_has_flag(s_toast, LV_OBJ_FLAG_HIDDEN) && due(frame.now_ms, s_toast_until)) {
    lv_obj_add_flag(s_toast, LV_OBJ_FLAG_HIDDEN);
  }
  refresh_air();
}
