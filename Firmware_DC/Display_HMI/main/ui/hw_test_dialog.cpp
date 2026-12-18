#include "ui/hw_test_dialog.h"

#include <cstdio>

#include "disp_hw_test.h"
#include "factory_test.h"
#include "protocol/CommTask.h"

#include "ui/alarm_layer.h"
#include "ui/baby_widgets.h"
#include "ui/theme.h"
#include "ui/ui_text.h"

namespace {

using namespace babyw;
using Phase = DispHwTest::Phase;

constexpr int kCardW = 780, kCardH = 460;
constexpr int kListY = 44, kListH = 300;
constexpr uint32_t kPassColor = 0x2E7D32, kFailColor = 0xC62828, kWarnColor = 0xB26A00,
                   kGreyColor = 0x666666;

// The steps in the order the board runs them (system/hw_test.cpp there).
const uint8_t kOrder[] = {
    FTEST_MB_SYSINFO,   FTEST_MB_INA3221,   FTEST_MB_CHARGER,  FTEST_MB_POWER_SRC, FTEST_MB_SKIN_ADC,
    FTEST_MB_ENV_SENSOR, FTEST_MB_SB_STATUS, FTEST_MB_SB_DOOR,  FTEST_MB_SB_CAMERA, FTEST_MB_AFE_PROBE,
    FTEST_MB_HMI_LINK,  FTEST_MB_GSM_AT,    FTEST_MB_GSM_SIM,  FTEST_MB_SIM_ACT,   FTEST_MB_GSM_SIGNAL,
    FTEST_MB_GSM_NET,   FTEST_MB_WIFI,      FTEST_MB_TB_PROVISION, FTEST_MB_TIME,  FTEST_MB_NVS,
    FTEST_MB_LITTLEFS,  FTEST_MB_STANDBY,   FTEST_MB_ACTUATORS, FTEST_MB_FAN_RPM,  FTEST_MB_HUMID_USB,
    FTEST_MB_BUZZER,    FTEST_MB_AFE_SPI,   FTEST_MB_SB_ENV,   FTEST_MB_SB_LIGHT,
};
constexpr int kRows = sizeof(kOrder) / sizeof(kOrder[0]);

ui_str_id_t nameOf(unsigned id)
{
  switch (id) {
  case FTEST_MB_SYSINFO: return STR_FT_SYSINFO;
  case FTEST_MB_INA3221: return STR_FT_CURRENT;
  case FTEST_MB_STANDBY: return STR_FT_STANDBY;
  case FTEST_MB_CHARGER: return STR_FT_CHARGER;
  case FTEST_MB_POWER_SRC: return STR_FT_PWRSRC;
  case FTEST_MB_SKIN_ADC: return STR_FT_SKINPROBE;
  case FTEST_MB_ENV_SENSOR: return STR_FT_AMBIENT;
  case FTEST_MB_SB_STATUS: return STR_FT_SB_STATUS;
  case FTEST_MB_SB_ENV: return STR_FT_SB_ENV;
  case FTEST_MB_SB_DOOR: return STR_FT_DOOR;
  case FTEST_MB_SB_LIGHT: return STR_FT_LIGHT;
  case FTEST_MB_SB_CAMERA: return STR_FT_CAMERA;
  case FTEST_MB_ACTUATORS: return STR_FT_ACTUATORS;
  case FTEST_MB_FAN_RPM: return STR_FT_FANRPM;
  case FTEST_MB_HUMID_USB: return STR_FT_HUMUSB;
  case FTEST_MB_BUZZER: return STR_FT_BUZZER;
  case FTEST_MB_AFE_SPI: return STR_FT_AFESPI;
  case FTEST_MB_AFE_PROBE: return STR_FT_SPO2;
  case FTEST_MB_HMI_LINK: return STR_FT_HMILINK;
  case FTEST_MB_GSM_AT: return STR_FT_GSMMODEM;
  case FTEST_MB_GSM_SIM: return STR_FT_SIM;
  case FTEST_MB_GSM_SIGNAL: return STR_FT_GSMSIGNAL;
  case FTEST_MB_GSM_NET: return STR_FT_GSMNET;
  case FTEST_MB_WIFI: return STR_FT_BOARDWIFI;
  case FTEST_MB_TB_PROVISION: return STR_FT_THINGSBOARD;
  case FTEST_MB_TIME: return STR_FT_TIME;
  case FTEST_MB_NVS: return STR_FT_BOARDNVS;
  case FTEST_MB_LITTLEFS: return STR_FT_LITTLEFS;
  default: return STR_FT_SIMACT;
  }
}

void statusOf(uint8_t st, ui_str_id_t *text, uint32_t *color)
{
  switch (st) {
  case FTEST_PASS: *text = STR_FT_PASS; *color = kPassColor; return;
  case FTEST_FAIL: *text = STR_FT_FAIL; *color = kFailColor; return;
  case FTEST_WARN: *text = STR_FT_WARN; *color = kWarnColor; return;
  case FTEST_SKIP: *text = STR_FT_SKIPPED; *color = kGreyColor; return;
  case FTEST_CONFIRM: *text = STR_FT_CONFIRM; *color = kWarnColor; return;
  case FTEST_WAIT: *text = STR_FT_WAIT; *color = kWarnColor; return;
  default: *text = STR_FT_RUNNING; *color = 0x2196F3; return;
  }
}

Card s_card         = {};
lv_obj_t *s_title   = nullptr;
lv_obj_t *s_air     = nullptr;
// The question before the run.
lv_obj_t *s_gate    = nullptr;
lv_obj_t *s_gate_text = nullptr;
lv_obj_t *s_gate_yes  = nullptr;
lv_obj_t *s_gate_no   = nullptr;
// The run.
lv_obj_t *s_list    = nullptr;
lv_obj_t *s_row[kRows] = {};
lv_obj_t *s_ask     = nullptr; // the question of the buzzer
lv_obj_t *s_ask_text = nullptr;
lv_obj_t *s_ask_yes  = nullptr;
lv_obj_t *s_ask_no   = nullptr;
lv_obj_t *s_status  = nullptr;
lv_obj_t *s_close   = nullptr;

bool s_gate_open       = true;
uint32_t s_painted_seq = 0xFFFFFFFFu;

UiFrame s_frame_copy   = {};
const UiFrame *s_frame = nullptr;

bool is_open()
{
  return s_card.overlay != nullptr && !lv_obj_has_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

void yes_cb(lv_event_t *)
{
  if (!Communication_HwTestStart()) {
    UiRoot_Toast(UiRoot_Text(STR_NO_BOARD_RESPONSE));
    return;
  }
  s_gate_open    = false;
  s_painted_seq  = 0xFFFFFFFFu;
  uiSetHidden(s_gate, true);
  uiSetHidden(s_list, false);
}

void confirm_cb(lv_event_t *e)
{
  Communication_HwTestConfirm(lv_event_get_user_data(e) != nullptr);
}

lv_obj_t *mkLabel(lv_obj_t *parent, const lv_font_t *font, uint32_t color)
{
  lv_obj_t *l = label(parent, font, lv_color_hex(color), "");
  lv_label_set_recolor(l, true);
  return l;
}

void paintRun(const DispHwTest &t)
{
  char text[160];
  for (int i = 0; i < kRows; i++) {
    const DispHwTest::Row &r = t.row(kOrder[i]);
    uiSetHidden(s_row[i], !r.seen);
    if (!r.seen) {
      continue;
    }
    ui_str_id_t st = STR_FT_RUNNING;
    uint32_t color = 0;
    statusOf(r.status, &st, &color);
    snprintf(text, sizeof(text), "#%06lX %s#  %s%s%s", static_cast<unsigned long>(color), UiRoot_Text(st),
             UiRoot_Text(nameOf(kOrder[i])), r.detail[0] != '\0' ? " - " : "", r.detail);
    uiSetText(s_row[i], text);
  }

  const bool asking = t.confirmId() != FTEST_ID_NONE;
  uiSetHidden(s_ask, !asking);
  uiSetText(s_ask_text, UiRoot_Text(STR_FT_ASK_BUZZER));
  uiSetText(lv_obj_get_child(s_ask_yes, 0), UiRoot_Text(STR_FT_YES));
  uiSetText(lv_obj_get_child(s_ask_no, 0), UiRoot_Text(STR_FT_NO));

  switch (t.phase()) {
  case Phase::Waiting:
    uiSetText(s_status, UiRoot_Text(STR_FT_WAITING_MB));
    break;
  case Phase::Running:
    uiSetText(s_status, UiRoot_Text(STR_FT_IN_PROGRESS_UC));
    break;
  case Phase::Done:
    // The first failed step comes into view: the operator sees why at once.
    for (int i = 0; i < kRows; i++) {
      if (t.row(kOrder[i]).seen && t.row(kOrder[i]).status == FTEST_FAIL) {
        lv_obj_scroll_to_view(s_row[i], LV_ANIM_OFF);
        break;
      }
    }
    snprintf(text, sizeof(text), UiRoot_Text(STR_FT_TALLY_FMT), static_cast<int>(t.fail()),
             static_cast<int>(t.warn()), static_cast<int>(t.pass()));
    uiSetText(s_status, text);
    break;
  case Phase::Rejected:
    uiSetText(s_status, UiRoot_Text(t.reject() == FTEST_REJECT_CONTROL_ACTIVE ? STR_FT_CONTROL_ACTIVE
                                    : t.reject() == FTEST_REJECT_BUSY        ? STR_FT_ALREADY_RUNNING
                                                                             : STR_FT_UNKNOWN_TEST));
    break;
  case Phase::NoAnswer:
    uiSetText(s_status, UiRoot_Text(STR_FT_NO_SUPPORT));
    break;
  case Phase::Stopped:
    uiSetText(s_status, UiRoot_Text(STR_FT_LINK_LOST));
    break;
  case Phase::Idle:
    uiSetText(s_status, "");
    break;
  }
}

} // namespace

void HwTestDialog_Create(lv_obj_t *screen)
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

  s_gate = lv_obj_create(c);
  lv_obj_remove_style_all(s_gate);
  lv_obj_set_size(s_gate, kCardW - 20, kListH + 60);
  lv_obj_align(s_gate, LV_ALIGN_TOP_MID, 0, kListY);
  s_gate_text = mkLabel(s_gate, &lv_font_montserrat_20, 0xC62828);
  lv_obj_set_width(s_gate_text, 640);
  lv_label_set_long_mode(s_gate_text, LV_LABEL_LONG_WRAP);
  lv_obj_align(s_gate_text, LV_ALIGN_TOP_MID, 0, 40);
  s_gate_yes = button(s_gate, 180, 60, lv_color_hex(kPassColor), "", yes_cb);
  lv_obj_align(s_gate_yes, LV_ALIGN_BOTTOM_MID, -110, -20);
  s_gate_no = button(s_gate, 180, 60, grey(), "", [](lv_event_t *) { HwTestDialog_Close(); });
  lv_obj_align(s_gate_no, LV_ALIGN_BOTTOM_MID, 110, -20);

  s_list = lv_obj_create(c);
  lv_obj_set_size(s_list, kCardW - 20, kListH);
  lv_obj_align(s_list, LV_ALIGN_TOP_MID, 0, kListY);
  lv_obj_set_flex_flow(s_list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(s_list, 4, LV_PART_MAIN);
  lv_obj_set_style_bg_color(s_list, lv_color_hex(0xEDF3F9), LV_PART_MAIN);
  lv_obj_set_style_border_width(s_list, 0, LV_PART_MAIN);
  for (int i = 0; i < kRows; i++) {
    s_row[i] = mkLabel(s_list, &lv_font_montserrat_16, 0x000000);
    lv_obj_set_width(s_row[i], kCardW - 60);
    lv_label_set_long_mode(s_row[i], LV_LABEL_LONG_DOT);
  }

  s_ask = lv_obj_create(c);
  lv_obj_set_size(s_ask, kCardW - 20, 64);
  lv_obj_align(s_ask, LV_ALIGN_TOP_MID, 0, kListY + kListH - 64);
  lv_obj_set_style_bg_color(s_ask, lv_color_hex(0xFFF3E0), LV_PART_MAIN);
  lv_obj_clear_flag(s_ask, LV_OBJ_FLAG_SCROLLABLE);
  s_ask_text = mkLabel(s_ask, &lv_font_montserrat_18, 0x000000);
  lv_obj_align(s_ask_text, LV_ALIGN_LEFT_MID, 4, 0);
  s_ask_no = button(s_ask, 110, 44, lv_color_hex(kFailColor), "", confirm_cb, nullptr);
  lv_obj_align(s_ask_no, LV_ALIGN_RIGHT_MID, -4, 0);
  s_ask_yes = button(s_ask, 110, 44, lv_color_hex(kPassColor), "", confirm_cb, reinterpret_cast<void *>(1));
  lv_obj_align(s_ask_yes, LV_ALIGN_RIGHT_MID, -124, 0);

  s_status = mkLabel(c, &lv_font_montserrat_18, 0x000000);
  lv_obj_set_width(s_status, 560);
  lv_label_set_long_mode(s_status, LV_LABEL_LONG_WRAP);
  lv_obj_align(s_status, LV_ALIGN_BOTTOM_LEFT, 4, -10);
  s_close = button(c, 170, 46, lv_color_hex(0x888888), "", [](lv_event_t *) { HwTestDialog_Close(); });
  lv_obj_align(s_close, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
}

void HwTestDialog_Open(void)
{
  AlarmLayer_CloseList();
  s_gate_open   = true;
  s_painted_seq = 0xFFFFFFFFu;
  uiSetHidden(s_gate, false);
  uiSetHidden(s_list, true);
  uiSetHidden(s_ask, true);
  lv_obj_clear_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(s_card.overlay);
  if (s_frame != nullptr) {
    HwTestDialog_Refresh(*s_frame);
  }
}

void HwTestDialog_Close(void)
{
  if (!is_open()) {
    return;
  }
  // A run left behind would go on with nobody looking: it is aborted.
  Communication_HwTestAbort();
  lv_obj_add_flag(s_card.overlay, LV_OBJ_FLAG_HIDDEN);
}

bool HwTestDialog_IsOpen(void)
{
  return is_open();
}

void HwTestDialog_Refresh(const UiFrame &frame)
{
  s_frame_copy = frame;
  s_frame      = &s_frame_copy;
  if (!is_open()) {
    return;
  }
  uiSetText(s_title, UiRoot_Text(STR_HW_TEST));
  char text[24];
  airText(s_frame, text, sizeof(text));
  uiSetText(s_air, text);
  uiSetText(lv_obj_get_child(s_close, 0), UiRoot_Text(STR_CLOSE_UC));
  if (s_gate_open) {
    char gate[400];
    snprintf(gate, sizeof(gate), "%s\n\n%s", UiRoot_Text(STR_FT_WARNING_UC), UiRoot_Text(STR_FT_EMPTY_WARNING));
    uiSetText(s_gate_text, gate);
    uiSetText(lv_obj_get_child(s_gate_yes, 0), UiRoot_Text(STR_FT_YES));
    uiSetText(lv_obj_get_child(s_gate_no, 0), UiRoot_Text(STR_FT_NO));
    uiSetText(s_status, "");
    return;
  }
  const DispHwTest &t = frame.snap->hw_test;
  if (t.seq() != s_painted_seq) {
    s_painted_seq = t.seq();
    paintRun(t);
  }
}
