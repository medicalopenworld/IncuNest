#include "ui/alarm_layer.h"

#include <cstdint>
#include <cstdio>

#include "lvgl.h"

#include "alarm_ids.h"
#include "disp_alarm_view.h"
#include "ui/confirm_off.h"
#include "ui/link_lost_layer.h"
#include "ui/photo_warning.h"
#include "ui/theme.h"

namespace {

// Sampled faster than the 200 ms refresh: the 250 ms half period of a HIGH
// alarm would otherwise alias into an irregular blink.
constexpr uint32_t kFlashTimerMs = 50;

// One row per possible alarm id (ids 1..ALARM_COUNT-1), created once: the list
// never allocates while an alarm is going on.
constexpr int kRows    = ALARM_COUNT - 1;
constexpr int kRowH    = 64;
constexpr int kRowGap  = 4;
constexpr int kListW   = 392;
// The list covers the right column only (phototherapy and humidity): the air
// temperature on the left stays visible (IEC 60601-2-19 201.12.1.105).
constexpr int kListX   = 800 - kListW - 4;

DispAlarmList s_list;

lv_obj_t *s_band       = nullptr;
lv_obj_t *s_title      = nullptr;
lv_obj_t *s_count      = nullptr;
lv_obj_t *s_head_btn   = nullptr;
lv_obj_t *s_head_label = nullptr;
int s_head_id                 = 0;
DispAlarmButton s_head_action = DispAlarmButton::None;
int s_band_priority           = -1; // priority whose colours the band has now

lv_obj_t *s_list_panel = nullptr;
lv_obj_t *s_list_title = nullptr;
lv_obj_t *s_list_close = nullptr;
lv_obj_t *s_list_close_label = nullptr;
lv_obj_t *s_list_rows  = nullptr;
lv_obj_t *s_list_empty = nullptr;
bool s_list_open       = false;
lv_coord_t s_band_y    = 0;
// The alarm texts of the last snapshot (static in ui_root, valid for ever),
// to fill the list at once when it is opened.
const DispAlarmTable *s_last_table = nullptr;

struct Row {
  lv_obj_t *obj;
  lv_obj_t *stripe;
  lv_obj_t *title;
  lv_obj_t *btn;
  lv_obj_t *btn_label;
  // What the operator sees in this row now: a touch acts on this id and this
  // button, not on whatever the list holds by the time the event runs.
  int id;
  DispAlarmButton action;
};
Row s_rows[kRows] = {};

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

void refresh_list(const DispAlarmTable &table);

void set_list_open(bool open)
{
  if (open) {
    // A dialog of the main screen left open would end up under the list,
    // which is on the top layer: its buttons out of sight and its overlay
    // still taking the touches, so a second touch on TURN OFF only cancelled
    // a question nobody could see (bench, 2026-12-14). Opening the list is
    // a new choice of the operator: the question is dropped, as CANCEL.
    ConfirmOff_Hide();
    PhotoWarning_Hide();
  }
  s_list_open = open;
  if (open && s_last_table != nullptr) {
    // Filled before it is drawn: no row of an older list is shown, and so
    // none can be touched.
    refresh_list(*s_last_table);
  }
  uiSetHidden(s_list_panel, !open);
}

// --- Events -----------------------------------------------------------------

void band_cb(lv_event_t *)
{
  set_list_open(!s_list_open);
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

void close_cb(lv_event_t *)
{
  set_list_open(false);
}

void flash_cb(lv_timer_t *)
{
  if (s_band_priority < 0 || lv_obj_has_flag(s_band, LV_OBJ_FLAG_HIDDEN)) {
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

void create_band()
{
  s_band = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(s_band);
  lv_obj_set_size(s_band, lv_pct(100), theme::kBandHeight);
  lv_obj_align(s_band, LV_ALIGN_TOP_MID, 0, 0);
  lv_obj_set_style_bg_opa(s_band, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_band, theme::alarmLow(), LV_PART_MAIN);
  lv_obj_clear_flag(s_band, LV_OBJ_FLAG_SCROLLABLE);
  // A touch on the band opens the list, the shortest way from "something is
  // sounding" to "I can act on it", as the banner of the current display.
  lv_obj_add_flag(s_band, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_band, band_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_flag(s_band, LV_OBJ_FLAG_HIDDEN);

  s_title = lv_label_create(s_band);
  lv_obj_set_width(s_title, 450);
  lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_font(s_title, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_label_set_text(s_title, "");
  lv_obj_align(s_title, LV_ALIGN_LEFT_MID, 16, 0);

  s_count = lv_label_create(s_band);
  lv_obj_set_width(s_count, 100);
  lv_label_set_long_mode(s_count, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(s_count, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_set_style_text_font(s_count, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_label_set_text(s_count, "");
  lv_obj_align(s_count, LV_ALIGN_LEFT_MID, 472, 0);

  s_head_btn = make_button(s_band, 210, 42, &lv_font_montserrat_18, &s_head_label);
  lv_obj_align(s_head_btn, LV_ALIGN_RIGHT_MID, -8, 0);
  lv_obj_add_event_cb(s_head_btn, head_btn_cb, LV_EVENT_CLICKED, nullptr);
}

void create_list()
{
  s_list_panel = lv_obj_create(lv_layer_top());
  lv_obj_set_size(s_list_panel, kListW, 480 - theme::kBandHeight - 8);
  lv_obj_set_pos(s_list_panel, kListX, theme::kBandHeight + 4);
  lv_obj_set_style_radius(s_list_panel, 10, LV_PART_MAIN);
  lv_obj_set_style_pad_all(s_list_panel, 0, LV_PART_MAIN);
  lv_obj_set_style_border_width(s_list_panel, 2, LV_PART_MAIN);
  lv_obj_set_style_border_color(s_list_panel, theme::headingButton(), LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_list_panel, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_clear_flag(s_list_panel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(s_list_panel, LV_OBJ_FLAG_HIDDEN);

  s_list_title = lv_label_create(s_list_panel);
  lv_obj_set_style_text_font(s_list_title, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_label_set_text(s_list_title, "");
  lv_obj_align(s_list_title, LV_ALIGN_TOP_LEFT, 12, 14);

  s_list_close = make_button(s_list_panel, 130, 40, &lv_font_montserrat_16, &s_list_close_label);
  lv_obj_set_style_bg_color(s_list_close, theme::headingButton(), LV_PART_MAIN);
  lv_obj_align(s_list_close, LV_ALIGN_TOP_RIGHT, -8, 6);
  lv_obj_add_event_cb(s_list_close, close_cb, LV_EVENT_CLICKED, nullptr);

  s_list_rows = lv_obj_create(s_list_panel);
  lv_obj_remove_style_all(s_list_rows);
  lv_obj_set_size(s_list_rows, kListW - 12, 480 - theme::kBandHeight - 8 - 64);
  lv_obj_set_pos(s_list_rows, 4, 56);
  lv_obj_set_scroll_dir(s_list_rows, LV_DIR_VER);

  s_list_empty = lv_label_create(s_list_rows);
  lv_obj_set_style_text_font(s_list_empty, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_label_set_text(s_list_empty, "");
  lv_obj_align(s_list_empty, LV_ALIGN_TOP_MID, 0, 16);

  for (int i = 0; i < kRows; i++) {
    Row &r = s_rows[i];
    r.obj  = lv_obj_create(s_list_rows);
    lv_obj_remove_style_all(r.obj);
    lv_obj_set_size(r.obj, kListW - 24, kRowH);
    lv_obj_set_pos(r.obj, 0, i * (kRowH + kRowGap));
    lv_obj_set_style_bg_opa(r.obj, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(r.obj, lv_color_hex(0xF0F0F0), LV_PART_MAIN);
    lv_obj_set_style_radius(r.obj, 6, LV_PART_MAIN);
    lv_obj_clear_flag(r.obj, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(r.obj, LV_OBJ_FLAG_HIDDEN);

    // Colour of the priority, steady in the list: the band already flashes.
    r.stripe = lv_obj_create(r.obj);
    lv_obj_remove_style_all(r.stripe);
    lv_obj_set_size(r.stripe, 10, kRowH);
    lv_obj_set_style_bg_opa(r.stripe, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(r.stripe, theme::alarmLow(), LV_PART_MAIN);
    lv_obj_set_style_radius(r.stripe, 6, LV_PART_MAIN);
    lv_obj_clear_flag(r.stripe, LV_OBJ_FLAG_CLICKABLE);

    r.title = lv_label_create(r.obj);
    lv_obj_set_size(r.title, 210, kRowH - 8);
    lv_label_set_long_mode(r.title, LV_LABEL_LONG_DOT);
    lv_obj_set_style_text_font(r.title, &lv_font_montserrat_16, LV_PART_MAIN);
    lv_label_set_text(r.title, "");
    lv_obj_align(r.title, LV_ALIGN_LEFT_MID, 18, 4);

    r.btn = make_button(r.obj, 128, 44, &lv_font_montserrat_14, &r.btn_label);
    lv_obj_align(r.btn, LV_ALIGN_RIGHT_MID, -6, 0);
    lv_obj_add_event_cb(r.btn, row_btn_cb, LV_EVENT_CLICKED,
                        reinterpret_cast<void *>(static_cast<intptr_t>(i)));
    r.id     = 0;
    r.action = DispAlarmButton::None;
  }
}

void refresh_list(const DispAlarmTable &table)
{
  uiSetText(s_list_title, UiRoot_Text(STR_ALARMS_UC));
  uiSetText(s_list_close_label, UiRoot_Text(STR_CLOSE_UC));
  uiSetText(s_list_empty, UiRoot_Text(STR_NO_ACTIVE_ALARMS));
  uiSetHidden(s_list_empty, s_list.count() > 0);

  char title[ALARM_TITLE_MAX_CHARS + 24];
  for (int i = 0; i < kRows; i++) {
    Row &r = s_rows[i];
    if (i >= s_list.count()) {
      uiSetHidden(r.obj, true);
      r.id     = 0;
      r.action = DispAlarmButton::None;
      continue;
    }
    const DispAlarmRow &row = s_list.row(i);
    r.id                    = row.id;
    r.action                = row.button;
    row_title(row, table, title, sizeof(title));
    uiSetText(r.title, title);
    uiSetBgColor(r.stripe, priority_on(row.priority));
    uiSetHidden(r.btn, row.button == DispAlarmButton::None);
    uiSetText(r.btn_label, button_text(row.button));
    uiSetHidden(r.obj, false);
  }
}

} // namespace

void AlarmLayer_Create(void)
{
  create_band();
  create_list();
  lv_timer_create(flash_cb, kFlashTimerMs, nullptr);
}

void AlarmLayer_Refresh(const UiFrame &frame)
{
  const DispLinkSnapshot &snap = *frame.snap;

  // The list follows the board's state. With no state since the link came up
  // there is nothing to show; with the link lost the last list stays (below
  // the link-lost band, which says it is not current) rather than vanish: an
  // alarm that disappears without being dealt with is worse than an old one.
  if (snap.state_known) {
    s_list.update(snap.state, snap.alarms, frame.now_ms);
  }

  // Below the link-lost band when it is shown, never under it.
  s_last_table            = &snap.alarms;
  const lv_coord_t band_y = LinkLostLayer_Shown() ? theme::kBandHeight : 0;
  if (s_band_y != band_y) {
    s_band_y = band_y;
    lv_obj_set_y(s_band, band_y);
    lv_obj_set_y(s_list_panel, band_y + theme::kBandHeight + 4);
    lv_obj_set_height(s_list_panel, 480 - band_y - theme::kBandHeight - 8);
  }

  const DispAlarmRow *head = s_list.head();
  if (head == nullptr) {
    s_band_priority = -1;
    s_head_id       = 0;
    s_head_action   = DispAlarmButton::None;
    uiSetHidden(s_band, true);
  } else {
    char title[ALARM_TITLE_MAX_CHARS + 24];
    row_title(*head, snap.alarms, title, sizeof(title));
    uiSetText(s_title, title);

    char count[32];
    snprintf(count, sizeof(count), "%d %s", s_list.count(), UiRoot_Text(STR_ACTIVE_F));
    uiSetText(s_count, count);

    s_head_id     = head->id;
    s_head_action = head->button;
    uiSetHidden(s_head_btn, head->button == DispAlarmButton::None);
    uiSetText(s_head_label, button_text(head->button));

    if (s_band_priority != head->priority) {
      s_band_priority        = head->priority;
      const lv_color_t text  = priority_text_color(head->priority);
      uiSetTextColor(s_title, text);
      uiSetTextColor(s_count, text);
      uiSetBgColor(s_band, priority_on(head->priority));
    }
    uiSetHidden(s_band, false);
  }

  if (s_list_open) {
    refresh_list(snap.alarms);
  }
}

void AlarmLayer_OpenList(void)
{
  set_list_open(true);
}

void AlarmLayer_CloseList(void)
{
  if (s_list_open) {
    set_list_open(false);
  }
}
