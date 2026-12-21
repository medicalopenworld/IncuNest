#include "ui/settings_dialog.h"

#include <cstdio>
#include <cstring>

#include "esp_app_desc.h"

#include "control_types.h" // NUM_LANGUAGES; before anything that reads protocol.h
#include "disp_command.h"
#include "disp_settings.h"
#include "protocol.h"
#include "system/settings_store.h"

#include "ui/alarm_layer.h"
#include "ui/baby_widgets.h"
#include "ui/screen_main.h"
#include "ui/hw_test_dialog.h"
#include "ui/service_dialog.h"
#include "ui/theme.h"
#include "ui/ui_text.h"

namespace {

using namespace babyw;

constexpr int kCardW = 780, kCardH = 460;

// Left column: one row per section. Right: the pane of the section chosen.
constexpr int kRowX = 0, kRowY = 70, kRowW = 240, kRowH = 54, kRowStep = 64;
constexpr int kPaneX = 256, kPaneY = 70, kPaneW = 504, kPaneH = 362;

enum Section { kInfo, kLanguage, kModes, kMaintenance, kSectionCount };
const ui_str_id_t kSectionTitle[kSectionCount] = {STR_INFO, STR_LANGUAGE, STR_MODES, STR_MAINT_UC};

// Each language in its own name, whatever the language in force: someone who
// cannot read the language of the screen must still find theirs. ASCII only,
// as the rest of the catalogue.
const char *const kLanguageName[NUM_LANGUAGES] = {"ESPANOL", "ENGLISH", "FRANCAIS", "PORTUGUES"};

Card s_card       = {};
lv_obj_t *s_title = nullptr;
int s_section     = kInfo;

lv_obj_t *s_row[kSectionCount]       = {};
lv_obj_t *s_row_label[kSectionCount] = {};
lv_obj_t *s_pane[kSectionCount]      = {};

// INFO
constexpr int kInfoRows = 5;
lv_obj_t *s_info_title[kInfoRows] = {};
lv_obj_t *s_info_value[kInfoRows] = {};

// LANGUAGE
lv_obj_t *s_lang_btn[NUM_LANGUAGES] = {};

// MODES
lv_obj_t *s_skin_label  = nullptr;
lv_obj_t *s_skin_switch = nullptr;
lv_obj_t *s_hum_label   = nullptr;
lv_obj_t *s_hum_switch  = nullptr;

// MAINTENANCE
lv_obj_t *s_svc_label  = nullptr;
lv_obj_t *s_svc_switch = nullptr;
lv_obj_t *s_svc_open   = nullptr;
lv_obj_t *s_hw_open    = nullptr; // HARDWARE TEST
lv_obj_t *s_hw_sub     = nullptr;

UiFrame s_frame_copy   = {};
const UiFrame *s_frame = nullptr;

bool is_open()
{
  return s_card.overlay != nullptr && !lv_obj_has_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

void set_checked(lv_obj_t *sw, bool on)
{
  if (lv_obj_has_state(sw, LV_STATE_CHECKED) != on) {
    if (on) {
      lv_obj_add_state(sw, LV_STATE_CHECKED);
    } else {
      lv_obj_clear_state(sw, LV_STATE_CHECKED);
    }
  }
}

void show_section(int section)
{
  s_section = section;
  for (int i = 0; i < kSectionCount; i++) {
    uiSetHidden(s_pane[i], i != section);
    uiSetBgColor(s_row[i], i == section ? blue() : lv_color_hex(0xEDF3F9));
    uiSetTextColor(s_row_label[i], i == section ? lv_color_hex(0xFFFFFF) : lv_color_hex(0x000000));
  }
}

void row_cb(lv_event_t *e)
{
  show_section(static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e))));
  if (s_frame != nullptr) {
    SettingsDialog_Refresh(*s_frame);
  }
}

// ---- LANGUAGE ------------------------------------------------------------------------

void language_cb(lv_event_t *e)
{
  const int lang = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  // RAM now, flash from the store task; the link task tells the board, which
  // writes the alarm texts.
  if (!SettingsStore_Set(DispSettingKey::Language, static_cast<uint8_t>(lang))) {
    UiRoot_Toast(UiRoot_Text(STR_SETTING_NOT_SAVED));
  }
}

// ---- MODES ---------------------------------------------------------------------------

void skin_switch_cb(lv_event_t *)
{
  const bool want = lv_obj_has_state(s_skin_switch, LV_STATE_CHECKED);
  DispIntent intent = {};
  if (want) {
    if (s_frame != nullptr && s_frame->state_live &&
        s_frame->snap->state.skinProbeState != SKIN_PROBE_VALID) {
      // The next refresh puts the switch back.
      UiRoot_Toast(UiRoot_Text(STR_SKIN_MODE_UNAVAILABLE), 4000);
      return;
    }
    intent.kind = DispIntentKind::SkinEnable;
  } else {
    // Regulating by skin, the control goes on by air with the last air set
    // point of the main screen.
    intent.kind       = DispIntentKind::SkinDisable;
    intent.air_tenths = ScreenMain_AirProposal();
  }
  // Without a current state the sender refuses and the screen says the board
  // is not answering; the next refresh puts the switch back.
  UiRoot_Submit(intent);
}

void hum_switch_cb(lv_event_t *)
{
  const bool want  = lv_obj_has_state(s_hum_switch, LV_STATE_CHECKED);
  const bool live  = s_frame != nullptr && s_frame->state_live;
  const bool h_on  = live && uiHumOn(s_frame->snap->state);
  // The setting only hides the humidity panel: the board knows nothing of it.
  // So it is never disabled over a running humidifier (the current display
  // switches the humidity off from here, without asking), nor without
  // knowing whether it runs. The next refresh puts the switch back.
  switch (dispHumEnChangeAllowed(want, live, h_on)) {
  case DispHumEnChange::HumidityRunning:
    UiRoot_Toast(UiRoot_Text(STR_HUM_ON_CANNOT_DISABLE), 4000);
    return;
  case DispHumEnChange::NoState:
    UiRoot_Toast(UiRoot_Text(STR_NO_BOARD_RESPONSE));
    return;
  case DispHumEnChange::Ok:
    break;
  }
  if (!SettingsStore_Set(DispSettingKey::HumidityEnabled, want ? 1 : 0)) {
    UiRoot_Toast(UiRoot_Text(STR_SETTING_NOT_SAVED));
  }
}

// ---- MAINTENANCE ---------------------------------------------------------------------

void svc_switch_cb(lv_event_t *)
{
  // The display's own setting: nothing goes to the board. The next refresh
  // puts the switch where the setting is.
  const bool want = lv_obj_has_state(s_svc_switch, LV_STATE_CHECKED);
  if (!SettingsStore_Set(DispSettingKey::ServiceReminder, want ? 1 : 0)) {
    UiRoot_Toast(UiRoot_Text(STR_SETTING_NOT_SAVED));
  }
}

void svc_open_cb(lv_event_t *)
{
  SettingsDialog_Close();
  ServiceDialog_Open();
}

// The hardware test switches the actuators on: only with every control and
// the phototherapy off, as in the current display (the board refuses it too).
bool hw_test_allowed(const UiFrame &frame)
{
  const DispState &st = frame.snap->state;
  return frame.state_live && st.actuation == 0 && st.phototherapy == 0;
}

void hw_open_cb(lv_event_t *)
{
  if (s_frame == nullptr || !hw_test_allowed(*s_frame)) {
    return;
  }
  SettingsDialog_Close();
  HwTestDialog_Open();
}

// ---- Building ------------------------------------------------------------------------

lv_obj_t *pane_create(int section)
{
  lv_obj_t *p = lv_obj_create(s_card.content);
  lv_obj_remove_style_all(p);
  lv_obj_set_size(p, kPaneW, kPaneH);
  lv_obj_align(p, LV_ALIGN_TOP_LEFT, kPaneX, kPaneY);
  lv_obj_clear_flag(p, LV_OBJ_FLAG_SCROLLABLE);
  s_pane[section] = p;
  return p;
}

// A light strip across the pane, with its text on the left.
lv_obj_t *strip(lv_obj_t *pane, int y, int h, const lv_font_t *font, lv_obj_t **text)
{
  lv_obj_t *row = lv_obj_create(pane);
  lv_obj_set_size(row, kPaneW, h);
  lv_obj_align(row, LV_ALIGN_TOP_LEFT, 0, y);
  lv_obj_set_style_radius(row, 8, LV_PART_MAIN);
  lv_obj_set_style_bg_color(row, lv_color_hex(0xEDF3F9), LV_PART_MAIN);
  lv_obj_set_style_border_width(row, 0, LV_PART_MAIN);
  lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);
  *text = label(row, font, lv_color_hex(0x000000), "");
  lv_obj_align(*text, LV_ALIGN_LEFT_MID, 4, 0);
  return row;
}

lv_obj_t *strip_switch(lv_obj_t *row, lv_event_cb_t cb)
{
  lv_obj_t *sw = lv_switch_create(row);
  lv_obj_set_size(sw, 90, 35); // as the current display
  lv_obj_align(sw, LV_ALIGN_RIGHT_MID, -4, 0);
  lv_obj_set_ext_click_area(sw, theme::kTouchExtNarrow);
  lv_obj_add_event_cb(sw, cb, LV_EVENT_VALUE_CHANGED, nullptr);
  return sw;
}

void build_rows()
{
  for (int i = 0; i < kSectionCount; i++) {
    lv_obj_t *b = lv_btn_create(s_card.content);
    lv_obj_set_size(b, kRowW, kRowH);
    lv_obj_align(b, LV_ALIGN_TOP_LEFT, kRowX, kRowY + i * kRowStep);
    lv_obj_set_style_radius(b, 8, LV_PART_MAIN);
    lv_obj_set_style_shadow_width(b, 0, LV_PART_MAIN);
    lv_obj_add_event_cb(b, row_cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<intptr_t>(i)));
    s_row[i]       = b;
    s_row_label[i] = label(b, &lv_font_montserrat_18, lv_color_hex(0x000000), "");
    lv_obj_align(s_row_label[i], LV_ALIGN_LEFT_MID, 4, 0);
  }
}

void build_info()
{
  lv_obj_t *pane = pane_create(kInfo);
  for (int i = 0; i < kInfoRows; i++) {
    lv_obj_t *row   = strip(pane, i * 66, 56, &lv_font_montserrat_14, &s_info_title[i]);
    s_info_value[i] = label(row, &lv_font_montserrat_18, lv_color_hex(0x2196F3), "");
    lv_obj_align(s_info_value[i], LV_ALIGN_RIGHT_MID, -4, 0);
  }
}

void build_language()
{
  lv_obj_t *pane = pane_create(kLanguage);
  for (int i = 0; i < NUM_LANGUAGES; i++) {
    s_lang_btn[i] = button(pane, 320, 62, grey(), kLanguageName[i], language_cb,
                           reinterpret_cast<void *>(static_cast<intptr_t>(i)), &lv_font_montserrat_20);
    lv_obj_align(s_lang_btn[i], LV_ALIGN_TOP_MID, 0, 8 + i * 76);
  }
}

void build_modes()
{
  lv_obj_t *pane = pane_create(kModes);
  lv_obj_t *row  = strip(pane, 0, 70, &lv_font_montserrat_18, &s_skin_label);
  s_skin_switch  = strip_switch(row, skin_switch_cb);
  row            = strip(pane, 82, 70, &lv_font_montserrat_18, &s_hum_label);
  s_hum_switch   = strip_switch(row, hum_switch_cb);
}

void build_maintenance()
{
  lv_obj_t *pane = pane_create(kMaintenance);
  lv_obj_t *row  = strip(pane, 0, 70, &lv_font_montserrat_18, &s_svc_label);
  s_svc_switch   = strip_switch(row, svc_switch_cb);
  // The hours of the actuators and DONE: the ACTUATOR SERVICE view.
  s_svc_open = button(pane, 300, 46, blue(), "", svc_open_cb);
  lv_obj_align(s_svc_open, LV_ALIGN_TOP_MID, 0, 100);
  s_hw_open = button(pane, 300, 46, blue(), "", hw_open_cb);
  lv_obj_align(s_hw_open, LV_ALIGN_TOP_MID, 0, 170);
  s_hw_sub = label(pane, &lv_font_montserrat_14, lv_color_hex(0x666666), "");
  lv_obj_align(s_hw_sub, LV_ALIGN_TOP_MID, 0, 222);
}

// ---- Refreshing ----------------------------------------------------------------------

void refresh_info(const UiFrame &frame)
{
  const DispLinkSnapshot &snap = *frame.snap;
  const DispState &st          = snap.state;
  char text[48];

  uiSetText(s_info_title[0], UiRoot_Text(STR_HMI_VERSION));
  uiSetText(s_info_value[0], esp_app_get_description()->version);

  // What the board last said of itself: shown while its state is known, also
  // with the link lost (it does not change), "--" before the first state.
  uiSetText(s_info_title[1], UiRoot_Text(STR_MB_VERSION));
  uiSetText(s_info_value[1], snap.state_known && st.fwVersion[0] != '\0' ? st.fwVersion : theme::kNoData);

  // One format everywhere: four digits, "--" for a board without a number.
  uiSetText(s_info_title[2], UiRoot_Text(STR_SERIAL_NUMBER));
  if (snap.state_known && st.serialNumber > 0) {
    snprintf(text, sizeof(text), "%04ld", st.serialNumber);
    uiSetText(s_info_value[2], text);
  } else {
    uiSetText(s_info_value[2], theme::kNoData);
  }

  uiSetText(s_info_title[3], UiRoot_Text(STR_CONNECTIVITY));
  ui_str_id_t conn = STR_CONN_UNKNOWN;
  switch (st.commStatus) {
  case COMM_STATUS_NONE:
    conn = STR_CONN_DISCONNECTED;
    break;
  case COMM_STATUS_GPRS:
    conn = STR_CONN_GPRS_ONLY;
    break;
  case COMM_STATUS_GPRS_SERVER:
    conn = STR_CONN_GPRS_SERVER;
    break;
  case COMM_STATUS_WIFI:
    conn = STR_CONN_WIFI_ONLY;
    break;
  case COMM_STATUS_WIFI_SERVER:
    conn = STR_CONN_WIFI_SERVER;
    break;
  default:
    break;
  }
  // The connection does change: only a current state says what it is.
  uiSetText(s_info_value[3], frame.state_live ? UiRoot_Text(conn) : theme::kNoData);

  // The 2G: why there is no link (sim refused, no coverage...). No alarm: it
  // tells, the therapy does not depend on it. Only a DC board sends it.
  static const ui_str_id_t kNet[] = {STR_NET_OFF,       STR_NET_STARTING, STR_NET_ONLINE,
                                     STR_NET_NO_ANSWER, STR_NET_NO_SIM,   STR_NET_PIN_NEEDED,
                                     STR_NET_DENIED,    STR_NET_NO_NETWORK, STR_NET_NO_DATA};
  static_assert(sizeof(kNet) / sizeof(kNet[0]) == NET_MODEM_NO_DATA + 1, "CTRL,NET");
  uiSetText(s_info_title[4], UiRoot_Text(STR_NET_2G));
  const bool net = frame.state_live && snap.net_known && snap.net_modem <= NET_MODEM_NO_DATA;
  uiSetText(s_info_value[4], net ? UiRoot_Text(kNet[snap.net_modem]) : theme::kNoData);
}

void refresh_language()
{
  const int lang = UiRoot_Lang();
  for (int i = 0; i < NUM_LANGUAGES; i++) {
    uiSetBgColor(s_lang_btn[i], i == lang ? blue() : grey());
  }
}

void refresh_modes(const UiFrame &frame)
{
  const DispLinkSnapshot &snap = *frame.snap;
  const bool live  = frame.state_live;
  const bool probe = live && snap.state.skinProbeState == SKIN_PROBE_VALID;
  // What was just asked while it is in flight, else what the board reports.
  bool on = live && snap.state.skinModeEnabled != 0;
  if (snap.cmd_status == DispCommandSender::Status::Pending) {
    if (snap.cmd_intent.kind == DispIntentKind::SkinEnable) {
      on = true;
    } else if (snap.cmd_intent.kind == DispIntentKind::SkinDisable) {
      on = false;
    }
  }
  // Without a probe the row says so, as the current display. The switch stays
  // while the mode is on, so that it can still be switched off.
  uiSetText(s_skin_label, UiRoot_Text((probe || !live) ? STR_SKIN_MODE : STR_NO_SKIN_PROBE));
  uiSetHidden(s_skin_switch, live && !probe && !on);
  uiSetOpa(s_skin_switch, live ? theme::kEnabledOpa : theme::kDisabledOpa);
  uiSetClickable(s_skin_switch, live);
  set_checked(s_skin_switch, on);

  // The display's own setting (NVS): what it holds, always.
  uiSetText(s_hum_label, UiRoot_Text(STR_HUMIDITY_CONTROL));
  set_checked(s_hum_switch, SettingsStore_Get().humidity_enabled);
}

void refresh_maintenance(const UiFrame &frame)
{
  uiSetText(s_svc_label, UiRoot_Text(STR_SVC_SWITCH));
  set_checked(s_svc_switch, SettingsStore_Get().service_reminder);
  uiSetText(lv_obj_get_child(s_svc_open, 0), UiRoot_Text(STR_SVC_BUTTON_UC));
  // Amber while something is due, as the SERVICE button of the current display.
  uiSetBgColor(s_svc_open, frame.snap->service.dueMask() != 0 ? lv_color_hex(0xB26A00) : blue());
  const bool hw = hw_test_allowed(frame);
  uiSetText(lv_obj_get_child(s_hw_open, 0), UiRoot_Text(STR_HW_TEST));
  uiSetOpa(s_hw_open, hw ? theme::kEnabledOpa : theme::kDisabledOpa);
  uiSetClickable(s_hw_open, hw);
  uiSetText(s_hw_sub, hw ? "" : UiRoot_Text(STR_HW_TEST_SUB));
}

} // namespace

void SettingsDialog_Create(lv_obj_t *screen)
{
  s_card = cardCreate(screen);
  cardSize(s_card, kCardW, kCardH);

  s_title = label(s_card.content, &lv_font_montserrat_28, lv_color_hex(0x000000), "");
  lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 6);
  lv_obj_t *x = button(s_card.content, 44, 44, red(), LV_SYMBOL_CLOSE,
                       [](lv_event_t *) { SettingsDialog_Close(); });
  lv_obj_align(x, LV_ALIGN_TOP_RIGHT, 0, 0);

  build_rows();
  build_info();
  build_language();
  build_modes();
  build_maintenance();
  show_section(kInfo);
}

void SettingsDialog_Open(void)
{
  // The alarm list is on the top layer and would cover the card.
  AlarmLayer_CloseList();
  show_section(kInfo);
  lv_obj_clear_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_card.overlay);
  if (s_frame != nullptr) {
    SettingsDialog_Refresh(*s_frame);
  }
}

void SettingsDialog_Close(void)
{
  lv_obj_add_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

bool SettingsDialog_IsOpen(void)
{
  return is_open();
}

void SettingsDialog_Refresh(const UiFrame &frame)
{
  s_frame_copy = frame;
  s_frame      = &s_frame_copy;
  if (!is_open()) {
    return;
  }
  uiSetText(s_title, UiRoot_Text(STR_SETTINGS));
  for (int i = 0; i < kSectionCount; i++) {
    uiSetText(s_row_label[i], UiRoot_Text(kSectionTitle[i]));
  }
  switch (s_section) {
  case kInfo:
    refresh_info(frame);
    break;
  case kLanguage:
    refresh_language();
    break;
  case kModes:
    refresh_modes(frame);
    break;
  case kMaintenance:
    refresh_maintenance(frame);
    break;
  default:
    break;
  }
}
