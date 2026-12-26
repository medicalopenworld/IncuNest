#include "ui/screen_main.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>

#include "disp_command.h"
#include "disp_profile.h"
#include "disp_settings.h"
#include "disp_wizard.h"
#include "protocol.h"
#include "ui/alarm_layer.h"
#include "ui/baby_identity.h"
#include "ui/baby_wizard.h"
#include "ui/confirm_off.h"
#include "ui/menu_dialog.h"
#include "ui/photo_warning.h"
#include "ui/theme.h"
#include "ui/ui_text.h"

LV_IMG_DECLARE(ui_img_1084506651);         // wind vector: the air panel
LV_IMG_DECLARE(ui_img_bebe_icon_png);      // baby: the skin panel
LV_IMG_DECLARE(ui_img_gota_png);           // drop: the humidity panel
LV_IMG_DECLARE(ui_img_flecha_png);         // arrow from measurement to set point
LV_IMG_DECLARE(ui_img_triangulo_abajo_png);
LV_IMG_DECLARE(ui_img_triangulo_arriba_png);
LV_IMG_DECLARE(ui_img_candado_png);        // padlock: locks the screen (D3)

namespace {

constexpr int kModeAir = kUiModeAir;

// Step of the phototherapy minutes, as the current display
// (PHOTO_TIMER_STEP_MINUTES of include/main.h).
constexpr int kPhotoStepMinutes = 20;

// --- What the screen knows between refreshes --------------------------------

const DispLinkSnapshot *s_snap = nullptr; // static in ui_root, valid for ever
bool s_state_live              = false;

// Set points the operator prepares while a control is off; TURN ON sends
// them. While the control runs they follow what the board reports, so after
// switching off the proposal is the value last used. Before the first state
// they do not exist (s_proposals_ready false): no value is ever invented.
bool s_proposals_ready = false;
int s_air_tenths       = kDispAirMinTenths;
int s_hum_pct          = kDispHumMinPct;
int s_photo_minutes    = kDispPhotoMinMinutes;

// --- Widgets ----------------------------------------------------------------

lv_obj_t *s_screen;
lv_obj_t *s_mark; // "DC" and the two versions, top left

lv_obj_t *s_clock_time;
lv_obj_t *s_clock_date;
lv_obj_t *s_badge_alarm;
lv_obj_t *s_badge_alarm_label;
lv_obj_t *s_badge_ok;
lv_obj_t *s_patient_name;   // the baby in charge (stage D5)
lv_obj_t *s_patient_detail;

// What each section shows below its header strip: hidden while its therapy
// is off, as in the current display (Alex, 2026-12-15).
lv_obj_t *s_temp_body;
lv_obj_t *s_photo_body;
lv_obj_t *s_hum_body;
lv_obj_t *s_hum_cont; // header and body: hidden with HUMIDITY CONTROL disabled
lv_obj_t *s_temp_card;      // Panel1 of the current display
lv_obj_t *s_temp_toggle;
lv_obj_t *s_temp_toggle_label;
lv_obj_t *s_temp_title;     // title and mode (IEC 60601-2-19 201.12.2.102)
lv_obj_t *s_air_panel;
lv_obj_t *s_air_title;
lv_obj_t *s_air_measured;
lv_obj_t *s_air_set;
lv_obj_t *s_air_power;
lv_obj_t *s_skin_panel;
lv_obj_t *s_skin_title;
lv_obj_t *s_skin_measured;
lv_obj_t *s_skin_set;
lv_obj_t *s_skin_power;
lv_obj_t *s_temp_set_label;
lv_obj_t *s_temp_down;
lv_obj_t *s_temp_up;

lv_obj_t *s_photo_title;
lv_obj_t *s_photo_toggle;
lv_obj_t *s_photo_toggle_label;
lv_obj_t *s_photo_panel;
lv_obj_t *s_photo_minus;
lv_obj_t *s_photo_plus;
lv_obj_t *s_photo_value;
lv_obj_t *s_photo_state;

lv_obj_t *s_hum_card;       // Panel3 of the current display
lv_obj_t *s_hum_header_title;
lv_obj_t *s_hum_toggle;
lv_obj_t *s_hum_toggle_label;
lv_obj_t *s_hum_title;
lv_obj_t *s_hum_measured;
lv_obj_t *s_hum_set;
lv_obj_t *s_hum_down;
lv_obj_t *s_hum_up;

// --- Pure helpers -----------------------------------------------------------

int clamp_int(int v, int lo, int hi)
{
  return v < lo ? lo : (v > hi ? hi : v);
}

// Values on the grid lo, lo + step, ... hi: the only ones a command may carry
// (dispBuildCommand() rejects anything off its step).
int grid_nearest(int v, int lo, int hi, int step)
{
  v = clamp_int(v, lo, hi);
  const int k = (v - lo + step / 2) / step;
  return clamp_int(lo + k * step, lo, hi);
}

// The next grid value above (dir > 0) or below (dir < 0) v, strictly. A value
// off the grid (a set point written by another display) goes to the grid
// value next to it in the direction asked, never two steps.
int grid_next(int v, int lo, int hi, int step, int dir)
{
  v = clamp_int(v, lo, hi);
  int g;
  if (dir > 0) {
    g = lo + ((v - lo) / step + 1) * step;
  } else {
    g = (v > lo) ? lo + ((v - lo - 1) / step) * step : lo;
  }
  return clamp_int(g, lo, hi);
}

int tenths_of(double celsius)
{
  return static_cast<int>(std::lround(celsius * 10.0));
}

bool temp_on(const DispState &st)
{
  return uiTempOn(st);
}

bool hum_on(const DispState &st)
{
  return uiHumOn(st);
}

// The intent still in flight, if it is of one of these kinds.
const DispIntent *pending_of(DispIntentKind a, DispIntentKind b)
{
  if (s_snap == nullptr || s_snap->cmd_status != DispCommandSender::Status::Pending) {
    return nullptr;
  }
  const DispIntent &i = s_snap->cmd_intent;
  return (i.kind == a || i.kind == b) ? &i : nullptr;
}

void format_tenths(int tenths, char *out, size_t len)
{
  const int a = tenths < 0 ? -tenths : tenths;
  // With the unit, as the current display writes it ("34.8°C").
  snprintf(out, len, "%s%d.%d\xC2\xB0" "C", tenths < 0 ? "-" : "", a / 10, a % 10);
}

// --- Events -----------------------------------------------------------------

void temp_toggle_cb(lv_event_t *)
{
  if (s_state_live && temp_on(s_snap->state)) {
    // One touch, as the current display (Alex, 2026-12-15: the confirmation
    // of decision A6 is withdrawn for now; no standard asks for it). Risk
    // accepted for E12: a stray touch switches the heat off; the air
    // temperature stays on screen and its deviation alarm follows.
    DispIntent intent = {};
    intent.kind       = DispIntentKind::TemperatureOff;
    UiRoot_Submit(intent);
    return;
  }
  if (!s_state_live) {
    // Refused by the sender (NoState or StaleState): the screen says the
    // board is not answering.
    DispIntent intent = {};
    intent.kind       = DispIntentKind::TemperatureOn;
    intent.air_tenths = s_air_tenths;
    UiRoot_Submit(intent);
    return;
  }
  // The wizard first (stage D5): which baby it is for, and the air set point
  // proposed for it. By skin only when the board was last left regulating by
  // skin, with its switch on and a valid probe.
  BabyWizardStart start = {};
  start.target          = dispWizardThermalTarget(s_snap->state);
  start.air_tenths      = s_air_tenths;
  BabyWizard_TurnOn(start);
}

// A touch on the air or the skin panel chooses what the temperature is
// regulated by, as in the current display; only while it runs.
void air_panel_cb(lv_event_t *)
{
  if (!s_state_live || !temp_on(s_snap->state) || s_snap->state.controlMode == kModeAir) {
    return;
  }
  DispIntent intent = {};
  intent.kind       = DispIntentKind::ModeAir;
  intent.air_tenths = s_air_tenths; // the last air set point used
  UiRoot_Submit(intent);
}

void skin_panel_cb(lv_event_t *)
{
  if (!s_state_live || !temp_on(s_snap->state) || s_snap->state.controlMode != kModeAir) {
    return;
  }
  if (s_snap->state.skinModeEnabled == 0) {
    return; // the skin mode is switched on in the settings first
  }
  if (s_snap->state.skinProbeState != SKIN_PROBE_VALID) {
    UiRoot_Toast(UiRoot_Text(STR_SKIN_MODE_UNAVAILABLE), 4000);
    return;
  }
  DispIntent intent = {};
  intent.kind       = DispIntentKind::ModeSkin; // set point fixed at 36.5
  UiRoot_Submit(intent);
}

void temp_arrow_cb(lv_event_t *e)
{
  const int dir = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  if (!s_state_live || !s_proposals_ready) {
    return;
  }
  const DispState &st = s_snap->state;
  if (!temp_on(st)) {
    // Off: only the proposal changes; nothing is sent until TURN ON.
    s_air_tenths = grid_next(s_air_tenths, kDispAirMinTenths, kDispAirMaxTenths,
                             kDispAirStepTenths, dir);
    return;
  }
  if (st.controlMode != kModeAir) {
    return; // the skin set point is fixed (36.5, decision A5)
  }
  // Step from what was last asked if it is still in flight, so that two quick
  // touches make two steps; otherwise from what the board reports.
  const DispIntent *p =
      pending_of(DispIntentKind::AirSetpoint, DispIntentKind::TemperatureOn);
  const int base = p ? p->air_tenths : tenths_of(st.airSetpoint);
  const int next =
      grid_next(base, kDispAirMinTenths, kDispAirMaxTenths, kDispAirStepTenths, dir);
  if (next == base) {
    return; // already at the limit (37.0 at most, decision A5)
  }
  DispIntent intent = {};
  intent.kind       = DispIntentKind::AirSetpoint;
  intent.air_tenths = next;
  UiRoot_Submit(intent);
}

void hum_toggle_cb(lv_event_t *)
{
  DispIntent intent = {};
  if (s_state_live && hum_on(s_snap->state)) {
    intent.kind = DispIntentKind::HumidityOff; // no confirmation (decision A6)
    UiRoot_Submit(intent);
    return;
  }
  if (!s_state_live) {
    intent.kind         = DispIntentKind::HumidityOn; // refused: no state
    intent.humidity_pct = s_hum_pct;
    UiRoot_Submit(intent);
    return;
  }
  // The wizard first, unless a baby is already in charge (stage D5).
  BabyWizardStart start = {};
  start.target          = DispWizTarget::Humidity;
  start.humidity_pct    = s_hum_pct;
  BabyWizard_TurnOn(start);
}

void hum_arrow_cb(lv_event_t *e)
{
  const int dir = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  if (!s_state_live || !s_proposals_ready) {
    return;
  }
  const DispState &st = s_snap->state;
  if (!hum_on(st)) {
    s_hum_pct = grid_next(s_hum_pct, kDispHumMinPct, kDispHumMaxPct, kDispHumStepPct, dir);
    return;
  }
  const DispIntent *p =
      pending_of(DispIntentKind::HumiditySetpoint, DispIntentKind::HumidityOn);
  const int base = p ? p->humidity_pct : static_cast<int>(std::lround(st.humiditySetpoint));
  const int next = grid_next(base, kDispHumMinPct, kDispHumMaxPct, kDispHumStepPct, dir);
  if (next == base) {
    return;
  }
  DispIntent intent   = {};
  intent.kind         = DispIntentKind::HumiditySetpoint;
  intent.humidity_pct = next;
  UiRoot_Submit(intent);
}

void photo_toggle_cb(lv_event_t *)
{
  if (s_state_live && s_snap->state.phototherapy != 0) {
    ConfirmOff_Show(DispIntentKind::PhototherapyOff); // decision A6
    return;
  }
  if (!s_state_live) {
    // No warning for a lamp that cannot be switched on: the sender refuses
    // and the screen says the board is not answering.
    DispIntent intent    = {};
    intent.kind          = DispIntentKind::PhototherapyOn;
    intent.photo_minutes = s_photo_minutes;
    UiRoot_Submit(intent);
    return;
  }
  // The wizard first, unless a baby is already in charge (stage D5); then
  // the eye protection warning, and only its TURN ON asks for the lamp
  // (IEC 60601-2-50 201.7.2.101). The minutes are chosen in the warning: the
  // panel is hidden while off.
  BabyWizardStart start = {};
  start.target          = DispWizTarget::Phototherapy;
  start.photo_minutes   = &s_photo_minutes;
  BabyWizard_TurnOn(start);
}

void photo_step_cb(lv_event_t *e)
{
  const int dir = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(e)));
  if (s_state_live && s_snap->state.phototherapy != 0) {
    return; // the board counts the running session; it is not changed here
  }
  s_photo_minutes = clamp_int(s_photo_minutes + dir * kPhotoStepMinutes, kDispPhotoMinMinutes,
                              kDispPhotoMaxMinutes);
}

void alarm_btn_cb(lv_event_t *)
{
  AlarmLayer_OpenList();
}

// --- Creation helpers -------------------------------------------------------

lv_obj_t *make_cont(lv_obj_t *parent, int w, int h, int x, int y)
{
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_size(o, w, h);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_align(o, LV_ALIGN_CENTER);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

// A themed card (white with a border), as the lv_obj panels of the current
// display.
lv_obj_t *make_card(lv_obj_t *parent, int w, int h, int x, int y)
{
  lv_obj_t *o = lv_obj_create(parent);
  lv_obj_set_size(o, w, h);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_align(o, LV_ALIGN_CENTER);
  lv_obj_clear_flag(o, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  return o;
}

lv_obj_t *make_label(lv_obj_t *parent, int x, int y, const lv_font_t *font,
                     lv_align_t align = LV_ALIGN_CENTER)
{
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_pos(l, x, y);
  lv_obj_set_align(l, align);
  if (font != nullptr) {
    lv_obj_set_style_text_font(l, font, LV_PART_MAIN);
  }
  lv_label_set_text(l, theme::kNoData);
  return l;
}

lv_obj_t *make_img(lv_obj_t *parent, const lv_img_dsc_t *src, int x, int y)
{
  lv_obj_t *img = lv_img_create(parent);
  lv_img_set_src(img, src);
  lv_obj_set_pos(img, x, y);
  lv_obj_set_align(img, LV_ALIGN_CENTER);
  lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
  return img;
}

// The arrow between a measurement and its set point (zoomed and recoloured
// as in the current display).
void make_flow_arrow(lv_obj_t *parent)
{
  lv_obj_t *a = make_img(parent, &ui_img_flecha_png, -15, 15);
  lv_img_set_zoom(a, 150);
  lv_obj_set_style_img_recolor(a, lv_color_hex(0x303030), LV_PART_MAIN);
  lv_obj_set_style_img_recolor_opa(a, LV_OPA_COVER, LV_PART_MAIN);
}

// Toggle of a control: 160 x 39, blue with "TURN ON" or red with "TURN OFF"
// (create_main_toggle_buttons() of ElementsCreation.cpp).
lv_obj_t *make_toggle(lv_obj_t *parent, int x, int y, lv_event_cb_t cb, lv_obj_t **label)
{
  lv_obj_t *btn = lv_btn_create(parent);
  lv_obj_set_size(btn, 160, 39);
  lv_obj_set_pos(btn, x, y);
  lv_obj_set_align(btn, LV_ALIGN_CENTER);
  lv_obj_set_style_bg_color(btn, theme::toggleUnknown(), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, LV_PART_MAIN);
  lv_obj_set_style_radius(btn, 8, LV_PART_MAIN);
  lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
  lv_obj_set_ext_click_area(btn, theme::kTouchExtNarrow);
  lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, nullptr);
  *label = lv_label_create(btn);
  lv_obj_set_style_text_font(*label, &lv_font_montserrat_16, LV_PART_MAIN);
  lv_obj_set_style_text_color(*label, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_label_set_text(*label, theme::kNoData);
  lv_obj_center(*label);
  return btn;
}

// Set point arrow: a 60 x 60 square that takes the touch, with the triangle of
// the current display on it.
lv_obj_t *make_arrow(lv_obj_t *parent, int x, int y, int dir, lv_event_cb_t cb)
{
  lv_obj_t *sq = lv_obj_create(parent);
  lv_obj_set_size(sq, 60, 60);
  lv_obj_set_pos(sq, x, y);
  lv_obj_set_align(sq, LV_ALIGN_CENTER);
  lv_obj_clear_flag(sq, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(sq, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_style_pad_all(sq, 0, LV_PART_MAIN);
  lv_obj_set_style_bg_color(sq, theme::panelInactive(), LV_PART_MAIN);
  lv_obj_set_ext_click_area(sq, theme::kTouchExtMedium);
  lv_obj_add_event_cb(sq, cb, LV_EVENT_CLICKED, reinterpret_cast<void *>(static_cast<intptr_t>(dir)));
  lv_obj_t *img =
      make_img(sq, dir > 0 ? &ui_img_triangulo_arriba_png : &ui_img_triangulo_abajo_png, 0, 0);
  lv_obj_clear_flag(img, LV_OBJ_FLAG_CLICKABLE);
  return sq;
}

lv_obj_t *make_power_bar(lv_obj_t *parent, int x, int y)
{
  lv_obj_t *bar = lv_bar_create(parent);
  lv_bar_set_range(bar, 0, theme::kPowerBarMax);
  lv_bar_set_value(bar, 0, LV_ANIM_OFF);
  lv_obj_set_size(bar, theme::kPowerBarWidth, theme::kPowerBarHeight); // taller: vertical
  lv_obj_set_pos(bar, x, y);
  lv_obj_set_align(bar, LV_ALIGN_CENTER);
  lv_obj_set_style_bg_color(bar, theme::powerBar(), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_clear_flag(bar, LV_OBJ_FLAG_CLICKABLE); // a touch on it is the panel's
  lv_obj_add_flag(bar, LV_OBJ_FLAG_HIDDEN);
  return bar;
}

void create_heading()
{
  // Clock of the board (CTRL,TIME): time over date, as the current heading.
  lv_obj_t *clock = make_cont(s_screen, 180, 55, theme::kHeadingClockX, -211);
  s_clock_time    = make_label(clock, 14, -11, &lv_font_montserrat_26, LV_ALIGN_LEFT_MID);
  s_clock_date    = make_label(clock, 14, 11, &lv_font_montserrat_14, LV_ALIGN_LEFT_MID);

  // Padlock: locks the screen at once, as the current one (at the centre of
  // the heading). The screen also locks by itself after 20 s without a touch
  // (disp_autolock).
  lv_obj_t *pad = lv_img_create(s_screen);
  lv_img_set_src(pad, &ui_img_candado_png);
  lv_obj_align(pad, LV_ALIGN_CENTER, 0, 28 - 240);
  lv_obj_add_flag(pad, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_ext_click_area(pad, 16);
  lv_obj_add_event_cb(pad, [](lv_event_t *) { UiRoot_LockNow(); }, LV_EVENT_CLICKED, nullptr);

  // The baby in charge while a therapy runs (stage D5): name and, below, the
  // corrected age and the days of life. Between the padlock and the alarm
  // button, as in the current display; it takes no touch.
  lv_obj_t *patient = make_cont(s_screen, 170, 44, 154, theme::kHeadingRowY);
  s_patient_name    = lv_label_create(patient);
  lv_obj_set_width(s_patient_name, 170);
  lv_label_set_long_mode(s_patient_name, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(s_patient_name, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_set_style_text_font(s_patient_name, &lv_font_montserrat_18, LV_PART_MAIN);
  lv_label_set_text(s_patient_name, "");
  lv_obj_align(s_patient_name, LV_ALIGN_TOP_MID, 0, 0);
  s_patient_detail = lv_label_create(patient);
  lv_obj_set_width(s_patient_detail, 170);
  lv_label_set_long_mode(s_patient_detail, LV_LABEL_LONG_DOT);
  lv_obj_set_style_text_align(s_patient_detail, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_set_style_text_font(s_patient_detail, &lv_font_montserrat_12, LV_PART_MAIN);
  lv_obj_set_style_text_color(s_patient_detail, lv_color_hex(0x555555), LV_PART_MAIN);
  lv_label_set_text(s_patient_detail, "");
  lv_obj_align(s_patient_detail, LV_ALIGN_BOTTOM_MID, 0, 0);
  lv_obj_add_flag(patient, LV_OBJ_FLAG_HIDDEN);

  // Menu button (stage D4): opens the menu, as in the current display.
  lv_obj_t *menu = lv_btn_create(s_screen);
  lv_obj_set_size(menu, theme::kHeadingBtnW, theme::kHeadingBtnH);
  lv_obj_set_pos(menu, theme::kHeadingMenuX, theme::kHeadingRowY);
  lv_obj_set_align(menu, LV_ALIGN_CENTER);
  lv_obj_set_style_radius(menu, 8, LV_PART_MAIN);
  lv_obj_set_style_bg_color(menu, theme::headingButton(), LV_PART_MAIN);
  lv_obj_set_style_shadow_width(menu, 0, LV_PART_MAIN);
  lv_obj_set_ext_click_area(menu, 8);
  lv_obj_add_event_cb(menu, [](lv_event_t *) { MenuDialog_Open(); }, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *menu_sym = lv_label_create(menu);
  lv_label_set_text(menu_sym, LV_SYMBOL_BARS);
  lv_obj_set_style_text_font(menu_sym, &lv_font_montserrat_28, LV_PART_MAIN);
  lv_obj_set_style_text_color(menu_sym, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_center(menu_sym);

  // Alarm button: opens the list of the alarm layer. Its badge says how many
  // alarms are present (red) or that there is none (green check).
  lv_obj_t *btn = lv_btn_create(s_screen);
  lv_obj_set_size(btn, theme::kHeadingBtnW, theme::kHeadingBtnH);
  lv_obj_set_pos(btn, theme::kHeadingAlarmX, theme::kHeadingRowY);
  lv_obj_set_align(btn, LV_ALIGN_CENTER);
  lv_obj_set_style_radius(btn, 8, LV_PART_MAIN);
  lv_obj_set_style_bg_color(btn, theme::headingButton(), LV_PART_MAIN);
  lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
  lv_obj_set_ext_click_area(btn, 8);
  lv_obj_add_event_cb(btn, alarm_btn_cb, LV_EVENT_CLICKED, nullptr);
  lv_obj_t *sym = lv_label_create(btn);
  lv_label_set_text(sym, LV_SYMBOL_BELL);
  lv_obj_set_style_text_font(sym, &lv_font_montserrat_28, LV_PART_MAIN);
  lv_obj_set_style_text_color(sym, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_center(sym);

  const int bx = theme::kHeadingAlarmX + theme::kHeadingBtnW / 2 - 4;
  const int by = theme::kHeadingRowY + theme::kHeadingBtnH / 2 - 10;
  for (int i = 0; i < 2; i++) {
    lv_obj_t *b = make_cont(s_screen, theme::kHeadingBadgeD, theme::kHeadingBadgeD, bx, by);
    lv_obj_set_style_radius(b, LV_RADIUS_CIRCLE, LV_PART_MAIN);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(b, i == 0 ? theme::badgeAlarm() : theme::badgeOk(), LV_PART_MAIN);
    lv_obj_set_style_border_color(b, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_obj_set_style_border_width(b, 2, LV_PART_MAIN);
    lv_obj_add_flag(b, LV_OBJ_FLAG_HIDDEN);
    lv_obj_t *l = lv_label_create(b);
    lv_obj_set_style_text_font(l, &lv_font_montserrat_14, LV_PART_MAIN);
    lv_obj_set_style_text_color(l, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
    lv_label_set_text(l, i == 0 ? "0" : LV_SYMBOL_OK);
    lv_obj_center(l);
    if (i == 0) {
      s_badge_alarm       = b;
      s_badge_alarm_label = l;
    } else {
      s_badge_ok = b;
    }
  }
}

void create_temperature()
{
  lv_obj_t *cont = make_cont(s_screen, 381, 421, -200, 24);
  lv_obj_t *body = make_cont(cont, 381, 421, 0, 0);
  s_temp_body    = body;

  // The card starts where its header strip starts, as in the current display
  // (it stood 10 px above it: bench, 2026-12-15).
  s_temp_card = make_card(body, 376, 411, 0, 5);
  lv_obj_set_style_bg_color(s_temp_card, theme::panelInactive(), LV_PART_MAIN);

  make_card(cont, 376, 50, 0, -176); // header strip (Panel4)
  s_temp_toggle = make_toggle(cont, -91, -176, temp_toggle_cb, &s_temp_toggle_label);
  // Right-aligned so that longer translations grow towards the centre and not
  // into the toggle.
  s_temp_title = make_label(cont, -20, -176, nullptr, LV_ALIGN_RIGHT_MID);

  // Air panel. Hidden with the temperature off, as the current display (Alex,
  // 2026-12-15; risk accepted for E12 against IEC 60601-2-19 201.12.1.105,
  // which D1 read as "never hidden").
  lv_obj_t *air = make_cont(body, 354, 136, 0, -83);
  s_air_panel   = make_card(air, 350, 127, 0, 0);
  lv_obj_set_style_bg_color(s_air_panel, theme::panelInactive(), LV_PART_MAIN);
  lv_obj_add_flag(s_air_panel, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_air_panel, air_panel_cb, LV_EVENT_CLICKED, nullptr);
  s_air_title = make_label(air, -50, -42, &lv_font_montserrat_20);
  make_img(air, &ui_img_1084506651, 0, -42);
  s_air_measured = make_label(air, -115, 15, &lv_font_montserrat_30);
  make_flow_arrow(air);
  s_air_set   = make_label(air, theme::kSetLabelX, 15, &lv_font_montserrat_30);
  s_air_power = make_power_bar(air, theme::kPowerBarX, 10);

  // Skin panel: measurement always; set point only when the board runs in
  // skin mode.
  lv_obj_t *skin = make_cont(body, 359, 134, 0, 138);
  s_skin_panel   = make_card(skin, 350, 127, 0, 0);
  lv_obj_set_style_bg_color(s_skin_panel, theme::panelInactive(), LV_PART_MAIN);
  lv_obj_add_flag(s_skin_panel, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(s_skin_panel, skin_panel_cb, LV_EVENT_CLICKED, nullptr);
  s_skin_title = make_label(skin, -50, -42, &lv_font_montserrat_20);
  make_img(skin, &ui_img_bebe_icon_png, 25, -42);
  s_skin_measured = make_label(skin, -115, 15, &lv_font_montserrat_30);
  make_flow_arrow(skin);
  s_skin_set   = make_label(skin, theme::kSetLabelX, 15, &lv_font_montserrat_30);
  s_skin_power = make_power_bar(skin, theme::kPowerBarX, 10);

  // Set point row between the two panels.
  s_temp_set_label = make_label(body, 0, 25, nullptr);
  s_temp_down      = make_arrow(body, -68, 26, -1, temp_arrow_cb);
  s_temp_up        = make_arrow(body, 67, 26, +1, temp_arrow_cb);
}

void create_phototherapy()
{
  lv_obj_t *head = make_cont(s_screen, 384, 54, 193, -153);
  make_card(head, 376, 52, -2, 1); // header strip (Panel2)
  s_photo_title  = make_label(head, 20, 1, nullptr, LV_ALIGN_LEFT_MID);
  s_photo_toggle = make_toggle(head, 83, 1, photo_toggle_cb, &s_photo_toggle_label);

  // The panel starts under its header strip and ends where it ended (it was
  // drawn over the bottom of the header: bench, 2026-12-15). Behind the
  // header, which it now overlaps.
  lv_obj_t *timer = make_cont(s_screen, 384, 152, 191, -102);
  lv_obj_move_background(timer);
  s_photo_body = timer;
  s_photo_panel = make_card(timer, 376, 152, 0, 0);
  lv_obj_set_style_bg_color(s_photo_panel, theme::panelInactive(), LV_PART_MAIN);

  for (int i = 0; i < 2; i++) {
    const int dir = i == 0 ? -1 : +1;
    lv_obj_t *btn = lv_btn_create(timer);
    lv_obj_set_size(btn, 50, 40);
    lv_obj_set_pos(btn, dir * 100, 6);
    lv_obj_set_align(btn, LV_ALIGN_CENTER);
    lv_obj_set_style_bg_color(btn, theme::panelLightGray(), LV_PART_MAIN);
    lv_obj_set_style_shadow_width(btn, 0, LV_PART_MAIN);
    lv_obj_set_ext_click_area(btn, theme::kTouchExtMedium);
    lv_obj_add_event_cb(btn, photo_step_cb, LV_EVENT_CLICKED,
                        reinterpret_cast<void *>(static_cast<intptr_t>(dir)));
    lv_obj_t *l = lv_label_create(btn);
    lv_label_set_text(l, dir < 0 ? "-" : "+");
    lv_obj_set_style_text_font(l, &lv_font_montserrat_26, LV_PART_MAIN);
    lv_obj_center(l);
    (dir < 0 ? s_photo_minus : s_photo_plus) = btn;
  }
  s_photo_value = make_label(timer, 0, 6, &lv_font_montserrat_26);
  s_photo_state = make_label(timer, 0, 49, &lv_font_montserrat_18);
}

void create_humidity()
{
  lv_obj_t *cont = make_cont(s_screen, 378, 248, 190, 111);
  s_hum_cont     = cont;
  s_hum_body     = make_cont(cont, 378, 248, 0, 0);
  // From the top of its header strip down to the bottom of the temperature
  // card: the arrows stood partly below it (bench, 2026-12-15).
  s_hum_card     = make_card(s_hum_body, 376, 247, 2, 0);
  lv_obj_set_style_bg_color(s_hum_card, theme::panelInactive(), LV_PART_MAIN);
  make_card(cont, 376, 51, 2, -98); // header strip (Panel6)
  s_hum_header_title = make_label(cont, 20, -98, nullptr, LV_ALIGN_LEFT_MID);
  s_hum_toggle       = make_toggle(cont, 86, -98, hum_toggle_cb, &s_hum_toggle_label);

  lv_obj_t *panel = make_cont(s_hum_body, 358, 220, 0, 18);
  s_hum_measured  = make_label(panel, -115, 15, &lv_font_montserrat_30);
  make_img(panel, &ui_img_gota_png, 25, -42);
  s_hum_title = make_label(panel, -65, -42, &lv_font_montserrat_20);
  make_flow_arrow(panel);
  s_hum_set  = make_label(panel, 115, 15, &lv_font_montserrat_30);
  s_hum_down = make_arrow(panel, -60, 70, -1, hum_arrow_cb);
  s_hum_up   = make_arrow(panel, 75, 70, +1, hum_arrow_cb);
}

// --- Refresh helpers ---------------------------------------------------------

void refresh_toggle(lv_obj_t *btn, lv_obj_t *label, bool known, bool on)
{
  if (!known) {
    // No current state: the button cannot say what a touch would do.
    uiSetBgColor(btn, theme::toggleUnknown());
    uiSetText(label, theme::kNoData);
    return;
  }
  uiSetBgColor(btn, on ? theme::toggleTurnOff() : theme::toggleTurnOn());
  uiSetText(label, UiRoot_Text(on ? STR_TURN_OFF : STR_TURN_ON));
}

void refresh_arrow(lv_obj_t *sq, bool usable)
{
  uiSetBgColor(sq, usable ? theme::panelActive() : theme::panelInactive());
  // The black triangle alone kept looking usable with the link lost (bench,
  // 2026-12-14): the whole square is dimmed as well.
  uiSetOpa(sq, usable ? theme::kEnabledOpa : theme::kDisabledOpa);
  uiSetClickable(sq, usable);
}

// The - and + of the phototherapy minutes: usable with a current state only.
void refresh_photo_step(lv_obj_t *btn, bool usable)
{
  uiSetOpa(btn, usable ? theme::kEnabledOpa : theme::kDisabledOpa);
  uiSetClickable(btn, usable);
}

void refresh_clock(const DispLinkSnapshot &snap)
{
  char time_text[32];
  char date_text[40];
  if (!uiClockText(snap.clock, time_text, sizeof(time_text), date_text, sizeof(date_text))) {
    uiSetText(s_clock_time, "--:--");
    uiSetText(s_clock_date, UiRoot_Text(STR_NO_TIME));
    return;
  }
  uiSetText(s_clock_time, time_text);
  uiSetText(s_clock_date, date_text);
}

void refresh_badge(const DispLinkSnapshot &snap, bool state_live)
{
  if (!state_live) {
    // An old count, or a green check, would be a statement about alarms the
    // display does not know right now.
    uiSetHidden(s_badge_alarm, true);
    uiSetHidden(s_badge_ok, true);
    return;
  }
  int count = 0;
  const uint32_t listed = snap.state.alarmBitmask | snap.state.latchedBitmask;
  for (int id = 1; id < ALARM_COUNT; id++) {
    if (listed & (1u << id)) {
      count++;
    }
  }
  if (count > 0) {
    char text[12];
    snprintf(text, sizeof(text), "%d", count);
    uiSetText(s_badge_alarm_label, text);
    // The colour of the highest priority present, as the band (IEC 60601-1-8
    // Table 2): red, yellow or cyan.
    switch (AlarmLayer_HighestPriority()) {
      case ALARM_PRIORITY_HIGH:
        uiSetBgColor(s_badge_alarm, theme::alarmHighOn());
        uiSetTextColor(s_badge_alarm_label, theme::alarmHighText());
        break;
      case ALARM_PRIORITY_MEDIUM:
        uiSetBgColor(s_badge_alarm, theme::alarmMediumOn());
        uiSetTextColor(s_badge_alarm_label, theme::alarmMediumText());
        break;
      default:
        uiSetBgColor(s_badge_alarm, theme::alarmLow());
        uiSetTextColor(s_badge_alarm_label, theme::alarmLowText());
        break;
    }
  }
  uiSetHidden(s_badge_alarm, count == 0);
  uiSetHidden(s_badge_ok, count != 0);
}

// The baby the board has in charge, with the name the display knows for it.
// Nothing when no therapy runs, nobody is in charge or the name is not known
// here (never a guess).
void refresh_patient(uint32_t seq)
{
  lv_obj_t *box = lv_obj_get_parent(s_patient_name);
  char name[kDispBabyNameLen], detail[48];
  if (seq == 0 || !BabyIdentity_Get(seq, name, sizeof(name), detail, sizeof(detail))) {
    uiSetHidden(box, true);
    return;
  }
  uiSetText(s_patient_name, name);
  uiSetText(s_patient_detail, detail);
  uiSetHidden(box, false);
}

} // namespace

int ScreenMain_AirProposal(void)
{
  return s_air_tenths;
}

lv_obj_t *ScreenMain_Create(void)
{
  s_screen = lv_obj_create(nullptr);
  lv_obj_clear_flag(s_screen, LV_OBJ_FLAG_SCROLLABLE);
  s_mark = theme::firmwareMark(s_screen, lv_color_hex(0x909090));
  create_heading();
  create_temperature();
  create_phototherapy();
  create_humidity();
  return s_screen;
}

void ScreenMain_Refresh(const UiFrame &frame)
{
  const DispLinkSnapshot &snap = *frame.snap;
  const DispState &st          = snap.state;
  const bool sl                = frame.state_live;
  s_snap                       = frame.snap;
  s_state_live                 = sl;
  theme::firmwareMarkRefresh(s_mark, snap.state_known ? snap.state.fwVersion : nullptr);

  const bool t_on     = sl && temp_on(st);
  const bool h_on     = sl && hum_on(st);
  const bool p_on     = sl && st.phototherapy != 0;
  // Shown while the last state says the therapy is on, also with the link
  // lost (its values then read "--"): a box that vanished would say "off".
  const bool known    = snap.state_seen;
  const bool air_mode = st.controlMode == kModeAir;
  char text[64]; // longest: "<temperature> - <skin>" in French
  uiSetHidden(s_temp_body, !(known && temp_on(st)));
  uiSetHidden(s_photo_body, !(known && st.phototherapy != 0));
  uiSetHidden(s_hum_body, !(known && hum_on(st)));
  // HUMIDITY CONTROL disabled hides the whole panel, never a humidifier that
  // the board says is running (dispHumidityPanelVisible).
  uiSetHidden(s_hum_cont, !dispHumidityPanelVisible(frame.humidity_enabled, known, hum_on(st)));

  // Proposals: born from the first state, then they follow the board while
  // its control runs. The air one only while the air rules: by skin the
  // board may hold no air set point at all (0 after a restart), and the last
  // one used here is what a touch on the air panel goes back to.
  if (sl) {
    if (!s_proposals_ready || (t_on && air_mode)) {
      s_air_tenths = grid_nearest(tenths_of(st.airSetpoint), kDispAirMinTenths,
                                  kDispAirMaxTenths, kDispAirStepTenths);
    }
    if (!s_proposals_ready || h_on) {
      s_hum_pct = grid_nearest(static_cast<int>(std::lround(st.humiditySetpoint)),
                               kDispHumMinPct, kDispHumMaxPct, kDispHumStepPct);
    }
    s_proposals_ready = true;
  }

  refresh_clock(snap);
  refresh_badge(snap, sl);
  refresh_patient(sl ? dispLiveBaby(st) : 0);

  // --- Temperature ---
  refresh_toggle(s_temp_toggle, s_temp_toggle_label, sl, t_on);
  if (t_on) {
    snprintf(text, sizeof(text), "%s - %s", UiRoot_Text(STR_TEMPERATURE),
             UiRoot_Text(air_mode ? STR_AIR : STR_SKIN));
    uiSetText(s_temp_title, text);
  } else {
    uiSetText(s_temp_title, UiRoot_Text(STR_TEMPERATURE));
  }
  uiSetText(s_air_title, UiRoot_Text(STR_AIR));
  uiSetText(s_skin_title, UiRoot_Text(STR_SKIN));
  uiSetText(s_temp_set_label, UiRoot_Text(STR_SET));

  // Measurements: "--" when not valid or not current, never an old figure.
  if (frame.tel_live && snap.tel.air_valid) {
    snprintf(text, sizeof(text), "%.1f\xC2\xB0" "C", static_cast<double>(snap.tel.air_c));
    uiSetText(s_air_measured, text);
  } else {
    uiSetText(s_air_measured, theme::kNoData);
  }
  if (frame.tel_live && snap.tel.skin_valid) {
    snprintf(text, sizeof(text), "%.1f\xC2\xB0" "C", static_cast<double>(snap.tel.skin_c));
    uiSetText(s_skin_measured, text);
  } else {
    uiSetText(s_skin_measured, theme::kNoData);
  }

  // Set points. Running in air mode: what the board reports, or what was just
  // asked while it is in flight (the result chip says it is pending). Off: the
  // proposal TURN ON will send.
  const bool air_running = t_on && air_mode;
  const bool skin_running = t_on && !air_mode;
  if (!sl || !s_proposals_ready) {
    uiSetText(s_air_set, theme::kNoData);
  } else if (air_running) {
    const DispIntent *p =
        pending_of(DispIntentKind::AirSetpoint, DispIntentKind::TemperatureOn);
    format_tenths(p ? p->air_tenths : tenths_of(st.airSetpoint), text, sizeof(text));
    uiSetText(s_air_set, text);
  } else if (skin_running) {
    uiSetText(s_air_set, theme::kNoData); // the air set point does not rule now
  } else {
    format_tenths(s_air_tenths, text, sizeof(text));
    uiSetText(s_air_set, text);
  }
  if (skin_running) {
    format_tenths(tenths_of(st.skinSetpoint), text, sizeof(text));
    uiSetText(s_skin_set, text);
  }
  uiSetHidden(s_skin_set, !skin_running);

  // The panel of the mode that rules is white; with the control off both are
  // grey (201.12.2.102: the mode is shown).
  uiSetBgColor(s_temp_card, t_on ? theme::panelActive() : theme::panelInactive());
  uiSetBgColor(s_air_panel, air_running ? theme::panelActive() : theme::panelInactive());
  uiSetBgColor(s_skin_panel, skin_running ? theme::panelActive() : theme::panelInactive());

  // Heater power that the board really applies (CTRL,DUTY), next to the set
  // point of the mode that rules.
  // A CTRL,DUTY that stopped coming is not shown as the power applied now.
  const bool power_live = t_on && frame.duty_live;
  const int duty        = clamp_int(snap.duty.heater, 0, theme::kPowerBarMax);
  uiSetHidden(s_air_power, !(power_live && air_mode));
  uiSetHidden(s_skin_power, !(power_live && !air_mode));
  uiSetBarValue(s_air_power, power_live ? duty : 0);
  uiSetBarValue(s_skin_power, power_live ? duty : 0);

  // Arrows: with a state, off (to prepare the proposal) or running in air
  // mode. Not in skin mode: its set point is fixed at 36.5.
  const bool temp_arrows = sl && s_proposals_ready && (!t_on || air_mode);
  refresh_arrow(s_temp_down, temp_arrows);
  refresh_arrow(s_temp_up, temp_arrows);

  // --- Phototherapy ---
  uiSetText(s_photo_title, UiRoot_Text(STR_PHOTOTHERAPY));
  refresh_toggle(s_photo_toggle, s_photo_toggle_label, sl, p_on);
  uiSetBgColor(s_photo_panel, p_on ? theme::panelActive() : theme::panelInactive());
  uiSetHidden(s_photo_minus, p_on);
  uiSetHidden(s_photo_plus, p_on);
  refresh_photo_step(s_photo_minus, sl);
  refresh_photo_step(s_photo_plus, sl);
  if (p_on) {
    // Minutes left, counted by the board (its timer, block B4). Rounded up:
    // "0:00" while the lamp is still on would read as "finished".
    double left = st.photoTimeRemaining;
    if (!(left > 0.0)) {
      left = 0.0;
    }
    const int minutes = static_cast<int>(std::ceil(left));
    snprintf(text, sizeof(text), "%d:%02d", minutes / 60, minutes % 60);
    uiSetText(s_photo_value, text);
    uiSetText(s_photo_state, UiRoot_Text(STR_PHOTO_RUNNING));
  } else {
    snprintf(text, sizeof(text), "%d min", s_photo_minutes);
    uiSetText(s_photo_value, text);
    uiSetText(s_photo_state, "");
  }

  // --- Humidity ---
  uiSetText(s_hum_header_title, UiRoot_Text(STR_HUMIDITY));
  uiSetText(s_hum_title, UiRoot_Text(STR_HUMIDITY));
  refresh_toggle(s_hum_toggle, s_hum_toggle_label, sl, h_on);
  uiSetBgColor(s_hum_card, h_on ? theme::panelActive() : theme::panelInactive());
  if (frame.tel_live && snap.tel.hum_valid) {
    snprintf(text, sizeof(text), "%d%%", snap.tel.hum_pct);
    uiSetText(s_hum_measured, text);
  } else {
    uiSetText(s_hum_measured, theme::kNoData);
  }
  if (!sl || !s_proposals_ready) {
    uiSetText(s_hum_set, theme::kNoData);
  } else if (h_on) {
    const DispIntent *p =
        pending_of(DispIntentKind::HumiditySetpoint, DispIntentKind::HumidityOn);
    snprintf(text, sizeof(text), "%d%%",
             p ? p->humidity_pct : static_cast<int>(std::lround(st.humiditySetpoint)));
    uiSetText(s_hum_set, text);
  } else {
    snprintf(text, sizeof(text), "%d%%", s_hum_pct);
    uiSetText(s_hum_set, text);
  }
  const bool hum_arrows = sl && s_proposals_ready;
  refresh_arrow(s_hum_down, hum_arrows);
  refresh_arrow(s_hum_up, hum_arrows);
}
