/*
 * Look of the screens of the display (stage D1): colours, sizes and a few
 * helpers that change a widget only when the value really changes.
 *
 * Colours and sizes are those of the current display (Firmware/Display_HMI:
 * src/ui/ElementsCreation.cpp, src/tasks/UITask.cpp, include/main.h and
 * include/config/display_config.h), so that the nurse sees the same screen.
 * Where a value comes from there, the place is written next to it.
 *
 * Why the helpers: every lv_label_set_text(), style change or flag change
 * invalidates the object and makes LVGL redraw it, even when the new value is
 * the old one. The screens are refreshed from a timer several times a second;
 * redrawing what did not change keeps the PSRAM busy and makes the image
 * shake (finding H-85). Each helper reads the current value first (a read
 * does not invalidate) and writes only on a difference.
 */
#pragma once

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "esp_app_desc.h"
#include "lvgl.h"

namespace theme {

// --- Panels (include/main.h, COLOR_PANEL_*) --------------------------------
// A panel of a control that is running is white; one that is off is light
// grey. The current display hides the panels of a control that is off; DC
// keeps them, so the measurements are always on screen (IEC 60601-2-19
// 201.12.1.105), in a grey light enough for the black figures to read well
// (the (100, 100, 100) of COLOR_PANEL_INACTIVE in include/main.h did not).
inline lv_color_t panelActive() { return lv_color_make(255, 255, 255); }
inline lv_color_t panelInactive() { return lv_color_make(222, 222, 222); }
inline lv_color_t panelLightGray() { return lv_color_make(150, 150, 150); }

// --- Buttons ----------------------------------------------------------------
// Header buttons (heading_square_btn of ElementsCreation.cpp).
inline lv_color_t headingButton() { return lv_color_hex(0x0075EE); }
// Toggle of each control (update_main_toggle_buttons of UITask.cpp): blue
// "TURN ON" while the control is off, red "TURN OFF" while it runs.
inline lv_color_t toggleTurnOn() { return lv_color_hex(0x4EC7FF); }
inline lv_color_t toggleTurnOff() { return lv_color_hex(0xFF4040); }
// No state from the board: the toggle cannot say what it would do.
inline lv_color_t toggleUnknown() { return lv_color_make(150, 150, 150); }

// --- Heater power bar (display_config.h, COLOR_POWER_BAR) -------------------
inline lv_color_t powerBar() { return lv_color_hex(0xFF8C00); }
constexpr int kPowerBarWidth  = 16; // POWER_BAR_WIDTH
constexpr int kPowerBarHeight = 48; // POWER_BAR_HEIGHT
constexpr int kPowerBarMax    = 255; // raw PWM duty of the board, not a percentage
// Set point label and power bar of the air and skin panels, centred x in the
// panel: a "30.0°C" in Montserrat 30 is about 98 px wide, and at 105 / 158 its
// last letter ran under the bar (bench screenshot, 2026-12-14). Now 8 px apart.
constexpr int kSetLabelX = 97;
constexpr int kPowerBarX = 162;
// Opacity of a control that cannot be used now (no current state of the
// board): dimmed, so it does not invite a touch that would do nothing.
constexpr lv_opa_t kEnabledOpa  = LV_OPA_COVER;
constexpr lv_opa_t kDisabledOpa = LV_OPA_40;

// --- Alarm signals ----------------------------------------------------------
// IEC 60601-1-8 6.3.2.2.1, Table 2: HIGH red flashing, MEDIUM yellow
// flashing, LOW cyan or yellow steady. The values are those of the banner of
// the current display (alarm_banner_update() of UITask.cpp): a bright and a
// dark tone per priority, alternated by the flashing.
inline lv_color_t alarmHighOn() { return lv_color_hex(0xFF5468); }
inline lv_color_t alarmHighOff() { return lv_color_hex(0x5A1822); }
inline lv_color_t alarmHighText() { return lv_color_hex(0xFFFFFF); }
inline lv_color_t alarmMediumOn() { return lv_color_hex(0xFFB436); }
inline lv_color_t alarmMediumOff() { return lv_color_hex(0x6A4810); }
inline lv_color_t alarmMediumText() { return lv_color_hex(0x1A1208); }
inline lv_color_t alarmLow() { return lv_color_hex(0x4EC7FF); } // cyan, steady
inline lv_color_t alarmLowText() { return lv_color_hex(0x0A1D26); }
// Badge of the alarm button: red with the count, green check with none.
inline lv_color_t badgeAlarm() { return lv_color_hex(0xE53935); }
inline lv_color_t badgeOk() { return lv_color_hex(0x2E9E44); }

// --- Command result ---------------------------------------------------------
inline lv_color_t statusPending() { return lv_color_hex(0x303030); }
inline lv_color_t statusDone() { return lv_color_hex(0x2E9E44); }
inline lv_color_t statusFailed() { return lv_color_hex(0xE53935); }

// --- Sizes ------------------------------------------------------------------
constexpr int kBandHeight = 52; // BANNER_HEIGHT_PX of the current display

// Touch areas wider than the drawing (display_config.h, TOUCH_EXT_*).
constexpr int kTouchExtSmall  = 40;
constexpr int kTouchExtMedium = 30;
constexpr int kTouchExtNarrow = 20;

// Heading row of the main screen (ElementsCreation.cpp, HEADING_*), offsets
// from the centre of the screen.
constexpr int kHeadingRowY   = -213;
constexpr int kHeadingClockX = 173 - 400;
constexpr int kHeadingAlarmX = 280;
constexpr int kHeadingMenuX  = 356; // HEADING_SLOT6_MENU of ElementsCreation.cpp
constexpr int kHeadingBtnW   = 56;
constexpr int kHeadingBtnH   = 48;
constexpr int kHeadingBadgeD = 24;

// Text shown instead of a value that is not valid or not current.
constexpr const char *kNoData = "--";

// Small "DC" in the top left corner of the main and lock screens, so that
// it is plain which display firmware runs (asked by Alex, 2026-12-15): the
// current one (ARD) looks much the same. Below it, the versions of the
// display and of the board (asked by Alex, 2026-12-19), so that a mixed pair
// (a DC board with an ARD display, or the other way round) shows at a glance;
// firmwareMarkRefresh() fills them. The corner is free in both screens (the
// clock starts at x = 97; the first reading at y = 85); the label takes no
// touch, and a long version is clipped, never drawn over the clock.
constexpr int kMarkW = 88;

inline lv_obj_t *firmwareMark(lv_obj_t *screen, lv_color_t color)
{
  lv_obj_t *mark = lv_label_create(screen);
  lv_label_set_text(mark, "DC");
  lv_obj_set_style_text_font(mark, &lv_font_montserrat_14, LV_PART_MAIN);
  lv_obj_set_style_text_color(mark, color, LV_PART_MAIN);
  lv_obj_set_width(mark, kMarkW);
  lv_label_set_long_mode(mark, LV_LABEL_LONG_CLIP);
  lv_obj_clear_flag(mark, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_align(mark, LV_ALIGN_TOP_LEFT, 6, 4);
  return mark;
}

} // namespace theme

// --- Helpers that only touch LVGL on a change -------------------------------

inline void uiSetText(lv_obj_t *label, const char *text)
{
  const char *now = lv_label_get_text(label);
  if (now == nullptr || std::strcmp(now, text) != 0) {
    lv_label_set_text(label, text);
  }
}

inline void uiSetHidden(lv_obj_t *obj, bool hidden)
{
  if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) != hidden) {
    if (hidden) {
      lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    }
  }
}

inline void uiSetBgColor(lv_obj_t *obj, lv_color_t color, lv_style_selector_t sel = LV_PART_MAIN)
{
  const lv_part_t part = lv_obj_style_get_selector_part(sel);
  if (lv_obj_get_style_bg_color(obj, part).full != color.full) {
    lv_obj_set_style_bg_color(obj, color, sel);
  }
}

inline void uiSetTextColor(lv_obj_t *obj, lv_color_t color)
{
  if (lv_obj_get_style_text_color(obj, LV_PART_MAIN).full != color.full) {
    lv_obj_set_style_text_color(obj, color, LV_PART_MAIN);
  }
}

inline void uiSetBarValue(lv_obj_t *bar, int32_t value)
{
  if (lv_bar_get_value(bar) != value) {
    lv_bar_set_value(bar, value, LV_ANIM_OFF);
  }
}

inline void uiSetOpa(lv_obj_t *obj, lv_opa_t opa)
{
  if (lv_obj_get_style_opa(obj, LV_PART_MAIN) != opa) {
    lv_obj_set_style_opa(obj, opa, LV_PART_MAIN);
  }
}

inline void uiSetClickable(lv_obj_t *obj, bool clickable)
{
  if (lv_obj_has_flag(obj, LV_OBJ_FLAG_CLICKABLE) != clickable) {
    if (clickable) {
      lv_obj_add_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    } else {
      lv_obj_clear_flag(obj, LV_OBJ_FLAG_CLICKABLE);
    }
  }
}

namespace theme {

// The three lines of the firmware mark: "DC", the version of this display and
// that of the board. board_version is null while the board has not said it
// (before its first state): the line then reads "--".
inline void firmwareMarkRefresh(lv_obj_t *mark, const char *board_version)
{
  char text[72]; // both versions at their longest (32 and 24 bytes) fit
  snprintf(text, sizeof(text), "DC\nHMI %s\nMB %s", esp_app_get_description()->version,
           board_version != nullptr && board_version[0] != '\0' ? board_version : kNoData);
  uiSetText(mark, text);
}

} // namespace theme
