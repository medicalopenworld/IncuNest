/*
 * Widgets shared by the screens that deal with the babies: the Babies screen
 * (baby_screen, stage D4), the wizard (baby_wizard) and the exit dialog
 * (baby_exit) of stage D5. Sizes and colours are those of the current display
 * (Firmware/Display_HMI: ui/BabyHistory.cpp, ui/BabyWizard.cpp,
 * ui/InputKeypad.cpp, ui/SexPicker.cpp).
 *
 * Every function runs in the user-interface task with the LVGL lock held.
 */
#pragma once

#include <cstddef>

#include "lvgl.h"

#include "ui/ui_root.h"

namespace babyw {

inline lv_color_t blue() { return lv_color_hex(0x0075EE); }
inline lv_color_t amber() { return lv_color_hex(0xE08800); }
inline lv_color_t green() { return lv_color_hex(0x00AA00); }
inline lv_color_t grey() { return lv_color_hex(0x888888); }
inline lv_color_t red() { return lv_color_hex(0xAA3333); }
inline lv_color_t ink() { return lv_color_hex(0x0B2E4F); }

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text);

// A button with a white text; cb on LV_EVENT_CLICKED with user as its data.
lv_obj_t *button(lv_obj_t *parent, int w, int h, lv_color_t color, const char *text,
                 lv_event_cb_t cb, void *user = nullptr,
                 const lv_font_t *font = &lv_font_montserrat_16);

// A veil over the whole screen (hidden), a white card at its centre and, in
// it, the content area the views are built in (20 px smaller than the card).
struct Card {
  lv_obj_t *overlay;
  lv_obj_t *card;
  lv_obj_t *content;
};
Card cardCreate(lv_obj_t *screen);
void cardSize(const Card &c, int w, int h);

// The text field and the keypad of a typing step, in a 760 x 440 content
// area: letters (a name) or digits (a number). Returns the text field.
lv_obj_t *keypad(lv_obj_t *content, bool digits, const char *initial);

// The row of the three sex buttons; cb gets kDispSex* as its user data.
void sexRow(lv_obj_t *content, lv_event_cb_t cb);

// "Air 33.1°C", or "Air --" when the measurement is not current. The air
// temperature stays in view on every screen that covers the main one
// (IEC 60601-2-19 201.12.1.105).
void airText(const UiFrame *frame, char *out, size_t len);

} // namespace babyw
