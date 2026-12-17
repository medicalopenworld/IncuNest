#include "ui/alarm_layer.h"

#include <cstdint>
#include <cstdio>
#include <ctime>

#include "lvgl.h"

#include "alarm_ids.h"
#include "disp_alarm_view.h"
#include "modules/control/alarm_test.h" // ALARM_TEST_IDLE
#include "ui/confirm_off.h"
#include "ui/link_lost_layer.h"
#include "ui/photo_warning.h"
#include "ui/theme.h"
#include "ui/trend_dialog.h"

namespace {

// Sampled faster than the 200 ms refresh: the 250 ms half period of a HIGH
// alarm would otherwise alias into an irregular blink.
constexpr uint32_t kFlashTimerMs = 50;

// One row per possible alarm id (ids 1..ALARM_COUNT-1), and one per entry of
// the log, created once: the centre never allocates while an alarm is going
// on.
constexpr int kRows    = ALARM_COUNT - 1;
constexpr int kLogRows = ALARM_HISTORY_CAPACITY;
constexpr int kRowH    = 60;
constexpr int kLogRowH = 56;
constexpr int kGap     = 4;
constexpr int kHeadH   = 30; // section headings
// The centre covers the whole width, as the current display's. The measured
// air temperature, which the main screen shows and the centre covers, goes
// into its header (IEC 60601-2-19 201.12.1.105: always visible).
constexpr int kPanelX = 4;
constexpr int kPanelW = 800 - 2 * kPanelX;
constexpr int kInnerW = kPanelW - 16;
constexpr int kRowW   = kInnerW - 16; // room for the scroll bar

// Answers of the board awaited for this long before saying they did not come.
constexpr uint32_t kAnswerTimeoutMs = 3000;
// The test plays LOW, MEDIUM and HIGH bursts with gaps of no priority between
// them (alarm_test.h). CTRL,STATE comes once a second, so the MEDIUM burst
// (1.2 s) is always seen within this time of the press, or the board refused.
constexpr uint32_t kTestStartMs = 3500;
// The test band stays up across the gaps between bursts: with one state a
// second and gaps of 0.5 s, two samples of the test may be 2 s apart (bench,
// 2026-12-15: with 1.5 s the band went out in the gap).
constexpr uint32_t kTestHoldMs = 2500;
constexpr uint32_t kMessageMs  = 4000;

DispAlarmList s_list;

lv_obj_t *s_band       = nullptr;
lv_obj_t *s_title      = nullptr;
lv_obj_t *s_count      = nullptr;
lv_obj_t *s_head_btn   = nullptr;
lv_obj_t *s_head_label = nullptr;
int s_head_id                 = 0;
DispAlarmButton s_head_action = DispAlarmButton::None;
int s_band_priority           = -1; // priority whose colours the band has now
lv_coord_t s_band_y           = -1;
bool s_band_shown             = false;

lv_obj_t *s_panel       = nullptr;
lv_obj_t *s_list_title  = nullptr;
lv_obj_t *s_air         = nullptr;
lv_obj_t *s_test_btn    = nullptr;
lv_obj_t *s_test_label  = nullptr;
lv_obj_t *s_trend_btn   = nullptr;
lv_obj_t *s_trend_label = nullptr;
lv_obj_t *s_close_btn   = nullptr;
lv_obj_t *s_close_label = nullptr;
lv_obj_t *s_scroll      = nullptr;
lv_obj_t *s_sec_active  = nullptr;
lv_obj_t *s_no_active   = nullptr;
lv_obj_t *s_sec_log     = nullptr;
lv_obj_t *s_log_note    = nullptr;
lv_obj_t *s_message     = nullptr;
lv_obj_t *s_message_label = nullptr;
bool s_open             = false;
lv_coord_t s_panel_y    = -1;

lv_obj_t *s_desc       = nullptr;
lv_obj_t *s_desc_title = nullptr;
lv_obj_t *s_desc_text  = nullptr;
lv_obj_t *s_desc_close = nullptr;
lv_obj_t *s_desc_close_label = nullptr;

// The last snapshot (static in ui_root, valid for ever), to fill the centre
// at once when it is opened.
const DispLinkSnapshot *s_snap = nullptr;
bool s_tel_live                = false;
// The last CTRL,STATE is current. Without it a SILENCE / RESUME / RESET would
// be dropped by the comm task (no state to send it on) with nothing on the
// screen to say so, and the list may be an old one: the buttons are hidden.
bool s_state_live              = false;

// Log: asked when the centre opens and again whenever the set of listed
// alarms changes while it is open.
enum class LogStatus : uint8_t { Loading, Shown, Failed };
LogStatus s_log_status   = LogStatus::Loading;
uint32_t s_log_req_ms    = 0;
uint32_t s_log_req_seq   = 0; // history_seq when it was asked
bool s_log_pending       = false;
uint32_t s_log_listed    = 0; // alarms listed when it was asked
uint32_t s_log_shown_seq = 0;

// Description of one alarm.
int s_desc_id           = 0;
uint32_t s_desc_req_ms  = 0;
uint32_t s_desc_req_seq = 0;
bool s_desc_waiting     = false;

// Alarm test.
bool s_test_req          = false;
uint32_t s_test_req_ms   = 0;
int s_test_prio          = -1;
uint32_t s_test_seen_ms  = 0;
uint32_t s_message_until = 0;
bool s_message_testing   = false; // the message says the test is running

struct Row {
  lv_obj_t *obj;
  lv_obj_t *stripe;
  lv_obj_t *title;
  lv_obj_t *sub;
  lv_obj_t *btn;
  lv_obj_t *btn_label;
  // What the operator sees in this row now: a touch acts on this id and this
  // button, not on whatever the list holds by the time the event runs.
  int id;
  DispAlarmButton action;
};
Row s_rows[kRows] = {};

struct LogRow {
  lv_obj_t *obj;
  lv_obj_t *stripe;
  lv_obj_t *title;
  lv_obj_t *when;
  lv_obj_t *value;
  int id;
};
LogRow s_log[kLogRows] = {};

// --- Helpers ----------------------------------------------------------------

void act(int id, DispAlarmButton action)
{
  switch (action) {
    case DispAlarmButton::Silence:
      Communication_SilenceAlarm(id, true);
      break;
    case DispAlarmButton::Resume:
      Communication_SilenceAlarm(id, false);
      break;
    case DispAlarmButton::Reset:
      Communication_ResetAlarm(id);
      break;
    case DispAlarmButton::None:
    default:
      break;
  }
}

const char *button_text(DispAlarmButton action)
{
  switch (action) {
    case DispAlarmButton::Silence:
      return UiRoot_Text(STR_SILENCE_UC);
    case DispAlarmButton::Resume:
      return UiRoot_Text(STR_RESUME_UC);
    case DispAlarmButton::Reset:
      return UiRoot_Text(STR_ACK_RESET_UC);
    case DispAlarmButton::None:
    default:
      return "";
  }
}

const char *priority_text(int priority)
{
  switch (priority) {
    case ALARM_PRIORITY_HIGH:
      return UiRoot_Text(STR_PRIO_HIGH);
    case ALARM_PRIORITY_MEDIUM:
      return UiRoot_Text(STR_PRIO_MEDIUM);
    default:
      return UiRoot_Text(STR_PRIO_LOW);
  }
}

// The title as the board sent it, with its priority mark already in front (no
// second mark is added: P-6 of the plan). Before the first CTRL,ALM of an id
// there is no title: its priority and number then.
void row_title(const DispAlarmRow &row, const DispAlarmTable &table, char *out, size_t len)
{
  if (row.text_known && row.id > 0 && row.id < ALARM_COUNT && table.known[row.id]) {
    snprintf(out, len, "%s", table.by_id[row.id].title);
  } else {
    snprintf(out, len, "%s #%d", priority_text(row.priority), row.id);
  }
}

lv_color_t priority_on(int priority)
{
  switch (priority) {
    case ALARM_PRIORITY_HIGH:
      return theme::alarmHighOn();
    case ALARM_PRIORITY_MEDIUM:
      return theme::alarmMediumOn();
    default:
      return theme::alarmLow();
  }
}

lv_color_t priority_off(int priority)
{
  switch (priority) {
    case ALARM_PRIORITY_HIGH:
      return theme::alarmHighOff();
    case ALARM_PRIORITY_MEDIUM:
      return theme::alarmMediumOff();
    default:
      return theme::alarmLow(); // LOW is steady: no off tone
  }
}

lv_color_t priority_text_color(int priority)
{
  switch (priority) {
    case ALARM_PRIORITY_HIGH:
      return theme::alarmHighText();
    case ALARM_PRIORITY_MEDIUM:
      return theme::alarmMediumText();
    default:
      return theme::alarmLowText();
  }
}

// Unit of the limit and value of an alarm in the log: what the condition
// measures (alarm_ids.h). None when it is not one of these.
const char *unit_of(int id)
{
  switch (id) {
    case ALARM_AIR_THERMAL_CUTOUT:
    case ALARM_SKIN_THERMAL_CUTOUT:
    case ALARM_AIR_TEMP_DEVIATION_HIGH:
    case ALARM_AIR_TEMP_DEVIATION_LOW:
    case ALARM_SKIN_TEMP_DEVIATION_HIGH:
    case ALARM_SKIN_TEMP_DEVIATION_LOW:
      return "\xC2\xB0" "C";
    case ALARM_HUMIDITY_DEVIATION:
      return "%";
    default:
      return "";
  }
}

// Local civil time of a UTC epoch of the board: its time-zone offset when the
// board has told it. The local day of it in *yday (to leave out the date of an
// end on the same day).
bool local_tm(uint32_t epoch, struct tm *out)
{
  if (epoch == 0) {
    return false;
  }
  const int tzq  = (s_snap != nullptr && s_snap->clock.time_known) ? s_snap->clock.board_time.tz_quarters : 0;
  const time_t t = static_cast<time_t>(epoch) + static_cast<time_t>(tzq) * 900;
  gmtime_r(&t, out);
  return true;
}

void format_when(const DispHistoryEntry &e, char *out, size_t len)
{
  struct tm a = {};
  struct tm b = {};
  char start[24];
  if (local_tm(e.raised_epoch, &a)) {
    snprintf(start, sizeof(start), "%02d/%02d %02d:%02d", a.tm_mday, a.tm_mon + 1, a.tm_hour,
             a.tm_min);
  } else {
    snprintf(start, sizeof(start), "%s", UiRoot_Text(STR_NO_TIME));
  }
  if (!e.resolved) {
    snprintf(out, len, "%s  -  %s", start, UiRoot_Text(STR_UNRESOLVED));
  } else if (!local_tm(e.cleared_epoch, &b)) {
    snprintf(out, len, "%s  ->  %s", start, UiRoot_Text(STR_RESOLVED));
  } else if (e.raised_epoch != 0 && a.tm_yday == b.tm_yday && a.tm_year == b.tm_year) {
    snprintf(out, len, "%s  ->  %02d:%02d", start, b.tm_hour, b.tm_min);
  } else {
    snprintf(out, len, "%s  ->  %02d/%02d %02d:%02d", start, b.tm_mday, b.tm_mon + 1, b.tm_hour,
             b.tm_min);
  }
}

void format_value(const DispHistoryEntry &e, char *out, size_t len)
{
  // A condition with no measurement and no limit (a fan failure) has 0 and 0.
  if (e.limit_centi == 0 && e.value_centi == 0) {
    out[0] = '\0';
    return;
  }
  const char *u = unit_of(e.id);
  snprintf(out, len, "%.1f%s  (%s %.1f%s)", e.value_centi / 100.0, u, UiRoot_Text(STR_LIMIT_SHORT),
           e.limit_centi / 100.0, u);
}

uint32_t listed_bits(const DispLinkSnapshot &snap)
{
  return snap.state.alarmBitmask | snap.state.latchedBitmask;
}

void show_message(const char *text, uint32_t now)
{
  uiSetText(s_message_label, text);
  uiSetHidden(s_message, false);
  s_message_until   = now + kMessageMs;
  s_message_testing = false;
}

void ask_log(uint32_t now)
{
  Communication_RequestAlarmHistory();
  s_log_pending = true;
  s_log_req_ms  = now;
  s_log_req_seq = s_snap != nullptr ? s_snap->history_seq : 0;
  s_log_listed  = s_snap != nullptr ? listed_bits(*s_snap) : 0;
}

void refresh_center(const DispLinkSnapshot &snap, uint32_t now);

void set_open(bool open)
{
  if (open) {
    // A dialog of the main screen left open would end up under the centre,
    // which is on the top layer: its buttons out of sight and its overlay
    // still taking the touches, so a second touch on TURN OFF only cancelled
    // a question nobody could see (bench, 2026-12-14). Opening the centre is
    // a new choice of the operator: the question is dropped, as CANCEL.
    ConfirmOff_Hide();
    PhotoWarning_Hide();
    s_log_status = LogStatus::Loading;
    ask_log(UiRoot_NowMs());
  } else {
    uiSetHidden(s_desc, true);
    s_desc_waiting = false;
  }
  s_open = open;
  if (open && s_snap != nullptr) {
    // Filled before it is drawn: no row of an older list is shown, and so
    // none can be touched.
    refresh_center(*s_snap, UiRoot_NowMs());
    lv_obj_scroll_to_y(s_scroll, 0, LV_ANIM_OFF);
  }
  uiSetHidden(s_panel, !open);
}

void open_desc(int id)
{
  if (id <= ALARM_NONE || id >= ALARM_COUNT) {
    return;
  }
  Communication_RequestAlarmDesc(id);
  s_desc_id       = id;
  s_desc_req_ms   = UiRoot_NowMs();
  s_desc_req_seq  = s_snap != nullptr ? s_snap->desc_seq : 0;
  s_desc_waiting  = true;
  // Until the answer comes: the title the centre already has, and "Loading".
  char title[ALARM_TITLE_MAX_CHARS + 24];
  snprintf(title, sizeof(title), "#%d", id);
  if (s_snap != nullptr && s_snap->alarms.known[id]) {
    snprintf(title, sizeof(title), "%s", s_snap->alarms.by_id[id].title);
  }
  uiSetText(s_desc_title, title);
  uiSetText(s_desc_text, UiRoot_Text(STR_LOADING));
  uiSetHidden(s_desc, false);
}

// --- Events -----------------------------------------------------------------

void band_cb(lv_event_t *)
{
  set_open(!s_open);
}

void head_btn_cb(lv_event_t *)
{
  act(s_head_id, s_head_action);
}

void row_btn_cb(lv_event_t *e)
{
  const intptr_t i = reinterpret_cast<intptr_t>(lv_event_get_user_data(e));
  if (i >= 0 && i < kRows) {
    act(s_rows[i].id, s_rows[i].action);
  }
}

void row_cb(lv_event_t *e)
{
  const intptr_t i = reinterpret_cast<intptr_t>(lv_event_get_user_data(e));
  if (i >= 0 && i < kRows) {
    open_desc(s_rows[i].id);
  }
}

void log_row_cb(lv_event_t *e)
{
  const intptr_t i = reinterpret_cast<intptr_t>(lv_event_get_user_data(e));
  if (i >= 0 && i < kLogRows) {
    open_desc(s_log[i].id);
  }
}

void close_cb(lv_event_t *)
{
  set_open(false);
}

void desc_close_cb(lv_event_t *)
{
  uiSetHidden(s_desc, true);
  s_desc_waiting = false;
}

void test_cb(lv_event_t *)
{
  // The board decides (it refuses a test over a real alarm, 6.3.2.2.2 of
  // IEC 60601-1-8); the centre only shows what came of it.
  Communication_AlarmTest();
  s_test_req    = true;
  s_test_req_ms = UiRoot_NowMs();
}

// The 24 h trend (stage D7). Its card is on the main screen: it closes this
// list when it opens, and does not open over an alarm.
void trend_cb(lv_event_t *)
{
  TrendDialog_Open();
}

void flash_cb(lv_timer_t *)
{
  if (s_band_priority < 0 || !s_band_shown) {
    return;
  }
  const bool on = dispAlarmFlashOn(s_band_priority, UiRoot_NowMs());
  uiSetBgColor(s_band, on ? priority_on(s_band_priority) : priority_off(s_band_priority));
}

// --- Creation ---------------------------------------------------------------

lv_obj_t *make_button(lv_obj_t *parent, int w, int h, const lv_font_t *font, lv_obj_t **label)
{
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_size(btn, w, h);
  lv_obj_set_style_radius(btn, 8, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_color(btn, lv_color_hex(0x202020), LV_PART_MAIN);
  *label = lv_label_create(btn);
  lv_obj_set_style_text_font(*label, font, LV_PART_MAIN);
  lv_obj_set_style_text_color(*label, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_label_set_text(*label, "");
  lv_obj_center(*label);
  return btn;
}

lv_obj_t *make_box(lv_obj_t *parent, int w, int h, lv_color_t bg)
{
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(o, bg, LV_PART_MAIN);
  lv_obj_set_style_radius(o, 6, LV_PART_MAIN);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
  return o;
}

lv_obj_t *make_text(lv_obj_t *parent, int w, const lv_font_t *font, lv_label_long_mode_t mode)
{
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_width(l, w);
  lv_label_set_long_mode(l, mode);
  lv_obj_set_style_text_font(l, font, LV_PART_MAIN);
  lv_label_set_text(l, "");
  return l;
}

void create_band()
{
  s_band = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_band);
  lv_obj_set_size(s_band, lv_pct(100), theme::kBandHeight);
  lv_obj_align(s_band, LV_ALIGN_TOP_MID, 0, 0);
  lv_obj_set_style_bg_opa(s_band, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_band, theme::alarmLow(), LV_PART_MAIN);
  lv_obj_clear_flag(s_band, LV_OBJ_FLAG_SCROLLABLE);
  // A touch on the band opens the centre, the shortest way from "something is
  // sounding" to "I can act on it", as the banner of the current display.
  lv_obj_add_flag(s_band, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_band, band_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(s_band, LV_OBJ_FLAG_HIDDEN);

  s_title = make_text(s_band, 340, &lv_font_montserrat_20, LV_LABEL_LONG_DOT);
  lv_obj_align(s_title, LV_ALIGN_LEFT_MID, 16, 0);

  // How many are present and, under it while a pause runs, the audio-paused
  // symbol with the time left (IEC 60601-1-8 6.8.5: the pause is indicated,
  // and how long it lasts).
  s_count = make_text(s_band, 218, &lv_font_montserrat_16, LV_LABEL_LONG_CLIP);
  lv_obj_set_style_text_align(s_count, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_align(s_count, LV_ALIGN_LEFT_MID, 362, 0);

  s_head_btn = make_button(s_band, 210, 42, &lv_font_montserrat_18, &s_head_label);
  lv_obj_align(s_head_btn, LV_ALIGN_RIGHT_MID, -8, 0);
  lv_obj_add_event_cb(s_head_btn, head_btn_cb, LV_EVENT_CLICKED, nullptr);
}

void create_rows()
{
  for (int i = 0; i < kRows; i++) {
    Row &r = s_rows[i];
    r.obj  = make_box(s_scroll, kRowW, kRowH, lv_color_hex(0xF0F0F0));
    // A touch on the row (not on its button) shows what the alarm means and
    // what to do (IEC 60601-1-8 6.3.2.2.2 b), the description of the board.
    lv_obj_add_flag(r.obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r.obj, row_cb, LV_EVENT_CLICKED,
                        reinterpret_cast<void *>(static_cast<intptr_t>(i)));
    lv_obj_add_flag(r.obj, LV_OBJ_FLAG_HIDDEN);

    // Colour of the priority, steady in the list: the band already flashes.
    r.stripe = make_box(r.obj, 10, kRowH, theme::alarmLow());

    r.title = make_text(r.obj, 480, &lv_font_montserrat_18, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(r.title, 22, 8);
    r.sub = make_text(r.obj, 480, &lv_font_montserrat_14, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(r.sub, 22, 34);

    r.btn = make_button(r.obj, 190, 46, &lv_font_montserrat_16, &r.btn_label);
    lv_obj_align(r.btn, LV_ALIGN_RIGHT_MID, -7, 0);
    lv_obj_add_event_cb(r.btn, row_btn_cb, LV_EVENT_CLICKED,
                        reinterpret_cast<void *>(static_cast<intptr_t>(i)));
    r.id     = 0;
    r.action = DispAlarmButton::None;
  }
  for (int i = 0; i < kLogRows; i++) {
    LogRow &r = s_log[i];
    r.obj     = make_box(s_scroll, kRowW, kLogRowH, lv_color_hex(0xF0F0F0));
    lv_obj_add_flag(r.obj, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(r.obj, log_row_cb, LV_EVENT_CLICKED,
                        reinterpret_cast<void *>(static_cast<intptr_t>(i)));
    lv_obj_add_flag(r.obj, LV_OBJ_FLAG_HIDDEN);
    r.stripe = make_box(r.obj, 10, kLogRowH, theme::alarmLow());
    r.title  = make_text(r.obj, 440, &lv_font_montserrat_16, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(r.title, 22, 6);
    r.when = make_text(r.obj, 440, &lv_font_montserrat_14, LV_LABEL_LONG_DOT);
    lv_obj_set_pos(r.when, 22, 32);
    r.value = make_text(r.obj, 270, &lv_font_montserrat_16, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_align(r.value, LV_TEXT_ALIGN_RIGHT, LV_PART_MAIN);
    lv_obj_align(r.value, LV_ALIGN_RIGHT_MID, -12, 0);
    r.id = 0;
  }
}

void create_desc()
{
  // A box over the centre, its own child: closed with the centre.
  s_desc = lv_obj_create(s_panel);
  lv_obj_set_size(s_desc, 640, 300);
  lv_obj_align(s_desc, LV_ALIGN_CENTER, 0, 10);
  lv_obj_set_style_radius(s_desc, 10, LV_PART_MAIN);
  lv_obj_set_style_border_width(s_desc, 3, LV_PART_MAIN);
  lv_obj_set_style_border_color(s_desc, theme::headingButton(), LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_desc, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_set_style_shadow_width(s_desc, 24, LV_PART_MAIN);
  lv_obj_set_style_shadow_opa(s_desc, LV_OPA_40, LV_PART_MAIN);
  lv_obj_clear_flag(s_desc, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_desc, LV_OBJ_FLAG_HIDDEN);

  s_desc_title = make_text(s_desc, 590, &lv_font_montserrat_20, LV_LABEL_LONG_DOT);
  lv_obj_align(s_desc_title, LV_ALIGN_TOP_LEFT, 4, 4);
  s_desc_text = make_text(s_desc, 590, &lv_font_montserrat_18, LV_LABEL_LONG_WRAP);
  lv_obj_align(s_desc_text, LV_ALIGN_TOP_LEFT, 4, 48);
  s_desc_close = make_button(s_desc, 150, 46, &lv_font_montserrat_16, &s_desc_close_label);
  lv_obj_set_style_bg_color(s_desc_close, theme::headingButton(), LV_PART_MAIN);
  lv_obj_align(s_desc_close, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
  lv_obj_add_event_cb(s_desc_close, desc_close_cb, LV_EVENT_CLICKED, nullptr);
}

void create_center()
{
  s_panel = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_panel, kPanelW, 480 - 8);
  lv_obj_set_pos(s_panel, kPanelX, 4);
  lv_obj_set_style_radius(s_panel, 10, LV_PART_MAIN);
  lv_obj_set_style_pad_all(s_panel, 0, LV_PART_MAIN);
  lv_obj_set_style_border_width(s_panel, 2, LV_PART_MAIN);
  lv_obj_set_style_border_color(s_panel, theme::headingButton(), LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_panel, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_clear_flag(s_panel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_panel, LV_OBJ_FLAG_HIDDEN);

  s_list_title = make_text(s_panel, 170, &lv_font_montserrat_20, LV_LABEL_LONG_DOT);
  lv_obj_align(s_list_title, LV_ALIGN_TOP_LEFT, 14, 16);

  s_air = make_text(s_panel, 200, &lv_font_montserrat_26, LV_LABEL_LONG_DOT);
  lv_obj_align(s_air, LV_ALIGN_TOP_LEFT, 190, 12);

  s_trend_btn = make_button(s_panel, 130, 44, &lv_font_montserrat_16, &s_trend_label);
  lv_obj_set_style_bg_color(s_trend_btn, theme::headingButton(), LV_PART_MAIN);
  lv_obj_align(s_trend_btn, LV_ALIGN_TOP_RIGHT, -264, 6);
  lv_obj_add_event_cb(s_trend_btn, trend_cb, LV_EVENT_CLICKED, nullptr);

  s_test_btn = make_button(s_panel, 120, 44, &lv_font_montserrat_16, &s_test_label);
  lv_obj_set_style_bg_color(s_test_btn, theme::headingButton(), LV_PART_MAIN);
  lv_obj_align(s_test_btn, LV_ALIGN_TOP_RIGHT, -136, 6);
  lv_obj_add_event_cb(s_test_btn, test_cb, LV_EVENT_CLICKED, nullptr);

  s_close_btn = make_button(s_panel, 120, 44, &lv_font_montserrat_16, &s_close_label);
  lv_obj_set_style_bg_color(s_close_btn, theme::alarmHighOn(), LV_PART_MAIN);
  lv_obj_align(s_close_btn, LV_ALIGN_TOP_RIGHT, -8, 6);
  lv_obj_add_event_cb(s_close_btn, close_cb, LV_EVENT_CLICKED, nullptr);

  s_scroll = lv_obj_create(s_panel);
  lv_obj_remove_style_all(s_scroll);
  lv_obj_set_pos(s_scroll, 8, 58);
  lv_obj_set_size(s_scroll, kInnerW, 480 - 8 - 66);
  lv_obj_set_scroll_dir(s_scroll, LV_DIR_VER);

  s_sec_active = make_text(s_scroll, kRowW, &lv_font_montserrat_18, LV_LABEL_LONG_DOT);
  s_no_active  = make_text(s_scroll, kRowW, &lv_font_montserrat_16, LV_LABEL_LONG_DOT);
  s_sec_log    = make_text(s_scroll, kRowW, &lv_font_montserrat_18, LV_LABEL_LONG_DOT);
  s_log_note   = make_text(s_scroll, kRowW, &lv_font_montserrat_16, LV_LABEL_LONG_DOT);
  // The rows go between these: positions set in refresh_center().
  create_rows();

  // What came of the last TEST, over the top of the list.
  s_message = make_box(s_panel, 520, 52, lv_color_hex(0x303030));
  lv_obj_align(s_message, LV_ALIGN_BOTTOM_MID, 0, -12);
  lv_obj_add_flag(s_message, LV_OBJ_FLAG_HIDDEN);
  s_message_label = make_text(s_message, 500, &lv_font_montserrat_16, LV_LABEL_LONG_WRAP);
  lv_obj_set_style_text_color(s_message_label, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_set_style_text_align(s_message_label, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_center(s_message_label);

  create_desc();
}

// Moves an object only when its place changes: setting the same place again
// still costs LVGL a layout pass.
void place(lv_obj_t *o, lv_coord_t y)
{
  if (lv_obj_get_y(o) != y) {
    lv_obj_set_y(o, y);
  }
}

void refresh_log(const DispLinkSnapshot &snap, uint32_t now, lv_coord_t *y)
{
  if (s_log_pending && snap.history_seq != s_log_req_seq) {
    s_log_pending   = false;
    s_log_status    = LogStatus::Shown;
    s_log_shown_seq = snap.history_seq;
  } else if (s_log_pending && now - s_log_req_ms > kAnswerTimeoutMs) {
    s_log_pending = false;
    // An older log stays rather than vanish; with none it says so.
    if (s_log_status != LogStatus::Shown) {
      s_log_status = LogStatus::Failed;
    }
  }
  const bool shown = s_log_status == LogStatus::Shown;
  const int n      = shown ? snap.history.count : 0;

  char text[64];
  snprintf(text, sizeof(text), "%s (%d)", UiRoot_Text(STR_LOG), n);
  uiSetText(s_sec_log, text);
  place(s_sec_log, *y);
  *y += kHeadH;

  const char *note = nullptr;
  if (s_log_status == LogStatus::Loading) {
    note = UiRoot_Text(STR_LOADING);
  } else if (s_log_status == LogStatus::Failed) {
    note = UiRoot_Text(STR_COULD_NOT_READ_LOG);
  } else if (n == 0) {
    note = UiRoot_Text(STR_NO_ALARMS_RECORDED);
  }
  uiSetHidden(s_log_note, note == nullptr);
  if (note != nullptr) {
    uiSetText(s_log_note, note);
    place(s_log_note, *y);
    *y += kHeadH;
  }

  char when[64];
  char value[64];
  for (int i = 0; i < kLogRows; i++) {
    LogRow &r = s_log[i];
    if (i >= n) {
      uiSetHidden(r.obj, true);
      r.id = 0;
      continue;
    }
    const DispHistoryEntry &e = snap.history.entries[i];
    r.id                      = e.id;
    uiSetText(r.title, e.title);
    format_when(e, when, sizeof(when));
    uiSetText(r.when, when);
    format_value(e, value, sizeof(value));
    uiSetText(r.value, value);
    uiSetBgColor(r.stripe, priority_on(e.priority));
    // Unresolved ones stand out, as in the current display.
    uiSetBgColor(r.obj, e.resolved ? lv_color_hex(0xEAF5EA) : lv_color_hex(0xFBE3E1));
    place(r.obj, *y);
    uiSetHidden(r.obj, false);
    *y += kLogRowH + kGap;
  }
}

void refresh_center(const DispLinkSnapshot &snap, uint32_t now)
{
  uiSetText(s_list_title, UiRoot_Text(STR_ALARMS_UC));
  uiSetText(s_test_label, UiRoot_Text(STR_TEST_UC));
  uiSetText(s_trend_label, UiRoot_Text(STR_TREND_UC));
  // Greyed while the trend may not open: an alarm present or latched, no
  // current state of the board, or the screen locked.
  uiSetOpa(s_trend_btn, TrendDialog_CanOpen() ? theme::kEnabledOpa : theme::kDisabledOpa);
  uiSetClickable(s_trend_btn, TrendDialog_CanOpen());
  uiSetText(s_close_label, UiRoot_Text(STR_CLOSE_UC));
  uiSetText(s_desc_close_label, UiRoot_Text(STR_CLOSE_UC));

  char text[64];
  if (s_tel_live && snap.tel.air_valid) {
    snprintf(text, sizeof(text), "%s %.1f\xC2\xB0" "C", UiRoot_Text(STR_AIR),
             static_cast<double>(snap.tel.air_c));
  } else {
    snprintf(text, sizeof(text), "%s %s", UiRoot_Text(STR_AIR), theme::kNoData);
  }
  uiSetText(s_air, text);

  // The log is asked again whenever the alarms listed change: a new one, one
  // resolved or reset.
  if (snap.state_known && listed_bits(snap) != s_log_listed) {
    ask_log(now);
  }

  lv_coord_t y = 0;
  snprintf(text, sizeof(text), "%s (%d)", UiRoot_Text(STR_ACTIVE_F), s_list.count());
  uiSetText(s_sec_active, text);
  place(s_sec_active, y);
  y += kHeadH;

  uiSetHidden(s_no_active, s_list.count() > 0);
  if (s_list.count() == 0) {
    uiSetText(s_no_active, UiRoot_Text(STR_NO_ACTIVE_ALARMS));
    place(s_no_active, y);
    y += kHeadH;
  }

  char title[ALARM_TITLE_MAX_CHARS + 24];
  char sub[64];
  for (int i = 0; i < kRows; i++) {
    Row &r = s_rows[i];
    if (i >= s_list.count()) {
      uiSetHidden(r.obj, true);
      r.id     = 0;
      r.action = DispAlarmButton::None;
      continue;
    }
    const DispAlarmRow &row = s_list.row(i);
    const DispAlarmButton button = s_state_live ? row.button : DispAlarmButton::None;
    r.id                    = row.id;
    r.action                = button;
    row_title(row, snap.alarms, title, sizeof(title));
    uiSetText(r.title, title);
    if (row.silenced) {
      snprintf(sub, sizeof(sub), "%s  -  %s", priority_text(row.priority), UiRoot_Text(STR_AUDIO_PAUSED));
    } else {
      snprintf(sub, sizeof(sub), "%s", priority_text(row.priority));
    }
    uiSetText(r.sub, sub);
    uiSetBgColor(r.stripe, priority_on(row.priority));
    uiSetHidden(r.btn, button == DispAlarmButton::None);
    uiSetText(r.btn_label, button_text(button));
    place(r.obj, y);
    uiSetHidden(r.obj, false);
    y += kRowH + kGap;
  }
  y += kGap * 2;
  refresh_log(snap, now, &y);

  // Description: the answer for the alarm asked, or that it did not come.
  if (s_desc_waiting && snap.desc_seq != s_desc_req_seq && snap.desc.id == s_desc_id) {
    s_desc_waiting = false;
    uiSetText(s_desc_title, snap.desc.title);
    uiSetText(s_desc_text, snap.desc.desc);
  } else if (s_desc_waiting && now - s_desc_req_ms > kAnswerTimeoutMs) {
    s_desc_waiting = false;
    uiSetText(s_desc_text, UiRoot_Text(STR_DESC_UNAVAILABLE));
  }
}

// What came of a TEST: once a burst of the test is seen it ran; if none is
// seen in time, the board refused it (an alarm present, 6.3.2.2.2).
void refresh_test(const DispLinkSnapshot &snap, uint32_t now)
{
  if (snap.state_known && snap.state.alarmTest != ALARM_TEST_IDLE) {
    s_test_prio    = snap.state.alarmTest;
    s_test_seen_ms = now;
    if (s_test_req) {
      s_test_req = false;
      show_message(UiRoot_Text(STR_TESTING_ALARM_SIGNALS), now);
      s_message_testing = true;
    }
    if (s_message_testing) {
      // Up for as long as the test band.
      s_message_until = now + kTestHoldMs;
    }
  }
  if (s_test_req && now - s_test_req_ms > kTestStartMs) {
    s_test_req = false;
    show_message(UiRoot_Text(snap.state_known && listed_bits(snap) != 0 ? STR_ALARM_ACTIVE_NO_TEST
                                                                        : STR_OPERATION_REFUSED),
                 now);
  }
  if (!lv_obj_has_flag(s_message, LV_OBJ_FLAG_HIDDEN) && static_cast<int32_t>(now - s_message_until) > 0) {
    uiSetHidden(s_message, true);
  }
}

void show_band(bool shown)
{
  s_band_shown = shown;
  uiSetHidden(s_band, !shown);
}

void set_band_priority(int priority)
{
  if (s_band_priority != priority) {
    s_band_priority       = priority;
    const lv_color_t text = priority_text_color(priority);
    uiSetTextColor(s_title, text);
    uiSetTextColor(s_count, text);
    uiSetBgColor(s_band, priority_on(priority));
  }
}

} // namespace

void AlarmLayer_Create(void)
{
  create_band();
  create_center();
  lv_timer_create(flash_cb, kFlashTimerMs, nullptr);
}

void AlarmLayer_Refresh(const UiFrame &frame)
{
  const DispLinkSnapshot &snap = *frame.snap;
  s_snap                       = frame.snap;
  s_tel_live                   = frame.tel_live;
  s_state_live                 = frame.state_live;

  // The list follows the board's state. With no state since the link came up
  // there is nothing to show; with the link lost the last list stays (below
  // the link-lost band, which says it is not current) rather than vanish: an
  // alarm that disappears without being dealt with is worse than an old one.
  if (snap.state_known) {
    s_list.update(snap.state, snap.alarms, frame.now_ms);
  }
  refresh_test(snap, frame.now_ms);

  const DispAlarmRow *head = s_list.head();
  const bool testing = s_test_prio >= 0 && frame.now_ms - s_test_seen_ms < kTestHoldMs;
  if (head != nullptr) {
    char title[ALARM_TITLE_MAX_CHARS + 24];
    row_title(*head, snap.alarms, title, sizeof(title));
    uiSetText(s_title, title);

    char count[96];
    const int left = snap.state_known ? snap.state.silenceLeftS : 0;
    if (left > 0) {
      snprintf(count, sizeof(count), "%d %s\n" LV_SYMBOL_MUTE " %s %d:%02d", s_list.count(),
               UiRoot_Text(STR_ACTIVE_F), UiRoot_Text(STR_AUDIO_PAUSED), left / 60, left % 60);
    } else {
      snprintf(count, sizeof(count), "%d %s", s_list.count(), UiRoot_Text(STR_ACTIVE_F));
    }
    uiSetText(s_count, count);

    s_head_id     = head->id;
    s_head_action = s_state_live ? head->button : DispAlarmButton::None;
    uiSetHidden(s_head_btn, s_head_action == DispAlarmButton::None);
    uiSetText(s_head_label, button_text(s_head_action));
    set_band_priority(head->priority);
    show_band(true);
  } else if (testing) {
    // The visual half of the alarm test (IEC 60601-2-19 201.12.3.105): the
    // band in the colours and flashing of the priority the board is playing.
    uiSetText(s_title, UiRoot_Text(STR_ALARM_TEST));
    uiSetText(s_count, "");
    s_head_id     = 0;
    s_head_action = DispAlarmButton::None;
    uiSetHidden(s_head_btn, true);
    set_band_priority(s_test_prio);
    show_band(true);
  } else {
    s_band_priority = -1;
    s_head_id       = 0;
    s_head_action   = DispAlarmButton::None;
    show_band(false);
  }

  // The band below the link-lost band when that is shown, never under it; the
  // centre below whatever band is shown.
  const lv_coord_t band_y = LinkLostLayer_Shown() ? theme::kBandHeight : 0;
  if (s_band_y != band_y) {
    s_band_y = band_y;
    lv_obj_set_y(s_band, band_y);
  }
  const lv_coord_t panel_y = band_y + (s_band_shown ? theme::kBandHeight : 0) + 4;
  if (s_panel_y != panel_y) {
    s_panel_y = panel_y;
    lv_obj_set_y(s_panel, panel_y);
    lv_obj_set_height(s_panel, 480 - panel_y - 4);
    lv_obj_set_height(s_scroll, 480 - panel_y - 4 - 66);
  }

  if (s_open) {
    refresh_center(snap, frame.now_ms);
  }
}

int AlarmLayer_HighestPriority(void)
{
  return s_list.highest_priority();
}

void AlarmLayer_OpenList(void)
{
  set_open(true);
}

void AlarmLayer_CloseList(void)
{
  if (s_open) {
    set_open(false);
  }
}

bool AlarmLayer_ListOpen(void)
{
  return s_open;
}
