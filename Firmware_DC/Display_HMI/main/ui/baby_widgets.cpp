#include "ui/baby_widgets.h"

#include <cstdint>
#include <cstdio>
#include <cstring>

#include "disp_profile.h"

#include "ui/theme.h"

namespace babyw {

namespace {

const char *kLetters[] = {"Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
                          "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
                          "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_BACKSPACE, "\n",
                          " ", ""};
const char *kDigits[] = {"1", "2", "3", "\n", "4", "5", "6", "\n", "7", "8", "9", "\n",
                         LV_SYMBOL_BACKSPACE, "0", ""};

void key_cb(lv_event_t *e)
{
  lv_obj_t *bm    = lv_event_get_target(e);
  lv_obj_t *ta    = static_cast<lv_obj_t *>(lv_event_get_user_data(e));
  const char *txt = lv_btnmatrix_get_btn_text(bm, lv_btnmatrix_get_selected_btn(bm));
  if (txt == nullptr || ta == nullptr) {
    return;
  }
  if (strcmp(txt, LV_SYMBOL_BACKSPACE) == 0) {
    lv_textarea_del_char(ta);
  } else {
    lv_textarea_add_text(ta, txt);
  }
}

} // namespace

lv_obj_t *label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text)
{
  lv_obj_t *l = lv_label_create(parent);
  lv_obj_set_style_text_font(l, font, LV_PART_MAIN);
  lv_obj_set_style_text_color(l, color, LV_PART_MAIN);
  lv_label_set_text(l, text);
  return l;
}

lv_obj_t *button(lv_obj_t *parent, int w, int h, lv_color_t color, const char *text,
                 lv_event_cb_t cb, void *user, const lv_font_t *font)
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

Card cardCreate(lv_obj_t *screen)
{
  Card c{};
  c.overlay = lv_obj_create(screen);
  lv_obj_remove_style_all(c.overlay);
  lv_obj_set_size(c.overlay, lv_pct(100), lv_pct(100));
  lv_obj_set_style_bg_color(c.overlay, lv_color_hex(0x000000), LV_PART_MAIN);
  lv_obj_set_style_bg_opa(c.overlay, LV_OPA_70, LV_PART_MAIN);
  lv_obj_add_flag(c.overlay, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(c.overlay, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(c.overlay, LV_OBJ_FLAG_HIDDEN);

  c.card = lv_obj_create(c.overlay);
  lv_obj_set_style_radius(c.card, 12, LV_PART_MAIN);
  lv_obj_set_style_bg_color(c.card, lv_color_hex(0xFFFFFF), LV_PART_MAIN);
  lv_obj_set_style_border_width(c.card, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_all(c.card, 0, LV_PART_MAIN);
  lv_obj_clear_flag(c.card, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_center(c.card);

  c.content = lv_obj_create(c.card);
  lv_obj_remove_style_all(c.content);
  lv_obj_center(c.content);
  lv_obj_clear_flag(c.content, LV_OBJ_FLAG_SCROLLABLE);
  return c;
}

void cardSize(const Card &c, int w, int h)
{
  lv_obj_set_size(c.card, w, h);
  lv_obj_set_size(c.content, w - 20, h - 20);
}

lv_obj_t *keypad(lv_obj_t *content, bool digits, const char *initial)
{
  lv_obj_t *ta = lv_textarea_create(content);
  lv_textarea_set_one_line(ta, true);
  lv_textarea_set_max_length(ta, digits ? 5 : kDispBabyNameLen - 1);
  lv_textarea_set_placeholder_text(ta, "...");
  lv_obj_set_size(ta, digits ? 220 : 520, 52);
  lv_obj_set_style_text_font(ta, &lv_font_montserrat_20, LV_PART_MAIN);
  lv_obj_set_style_text_align(ta, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  lv_obj_align(ta, LV_ALIGN_TOP_MID, 0, 40);
  lv_obj_clear_flag(ta, LV_OBJ_FLAG_CLICK_FOCUSABLE);
  lv_textarea_set_text(ta, initial);

  lv_obj_t *kb = lv_btnmatrix_create(content);
  lv_btnmatrix_set_map(kb, digits ? kDigits : kLetters);
  lv_obj_set_size(kb, digits ? 420 : 750, 250);
  lv_obj_set_style_text_font(kb, &lv_font_montserrat_20, LV_PART_ITEMS);
  lv_obj_align(kb, LV_ALIGN_BOTTOM_MID, 0, -4);
  lv_obj_add_event_cb(kb, key_cb, LV_EVENT_VALUE_CHANGED, ta);
  return ta;
}

void sexRow(lv_obj_t *content, lv_event_cb_t cb)
{
  lv_obj_t *row = lv_obj_create(content);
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
    lv_obj_t *b = button(row, 190, 110, lv_color_hex(it.color), UiRoot_Text(it.text), cb,
                         reinterpret_cast<void *>(intptr_t(it.code)), &lv_font_montserrat_20);
    lv_obj_set_style_radius(b, 10, LV_PART_MAIN);
  }
}

void airText(const UiFrame *frame, char *out, size_t len)
{
  if (frame != nullptr && frame->tel_live && frame->snap->tel.air_valid) {
    snprintf(out, len, "%s %.1f\xC2\xB0" "C", UiRoot_Text(STR_AIR),
             static_cast<double>(frame->snap->tel.air_c));
  } else {
    snprintf(out, len, "%s %s", UiRoot_Text(STR_AIR), theme::kNoData);
  }
}

} // namespace babyw
