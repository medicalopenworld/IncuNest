// Texts of the display in the four languages of the unit (stage D1 of the
// display, incunest_dc_i18n, copied from Firmware/Display_HMI).
#include <unity.h>

#include <cstring>

#include "control_types.h"
#include "ui/i18n.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

// The catalogue read straight from the .def, so an empty cell is seen as
// such (UI_StrIn() would hide it behind the English fallback).
struct Row {
  const char *id;
  const char *text[UI_LANG_COUNT];
};
const Row kRows[] = {
#define UI_STR(id, es, en, fr, pt) {#id, {es, en, fr, pt}},
#include "ui/i18n_strings.def"
#undef UI_STR
};
constexpr int kRowCount = static_cast<int>(sizeof(kRows) / sizeof(kRows[0]));

} // namespace

void test_languages_follow_the_protocol_order(void)
{
  TEST_ASSERT_EQUAL_INT(4, UI_LANG_COUNT);
  TEST_ASSERT_EQUAL_INT(SPANISH, LANG_ES);
  TEST_ASSERT_EQUAL_INT(ENGLISH, LANG_EN);
  TEST_ASSERT_EQUAL_INT(FRENCH, LANG_FR);
  TEST_ASSERT_EQUAL_INT(PORTUGUESE, LANG_PT);
  TEST_ASSERT_EQUAL_INT(NUM_LANGUAGES, UI_LANG_COUNT);
  TEST_ASSERT_EQUAL_INT(UI_STR_COUNT, kRowCount);
  TEST_ASSERT_TRUE(UI_LangIsValid(0));
  TEST_ASSERT_TRUE(UI_LangIsValid(3));
  TEST_ASSERT_FALSE(UI_LangIsValid(4));
  TEST_ASSERT_FALSE(UI_LangIsValid(-1));
}

void test_four_languages_complete(void)
{
  for (int id = 0; id < kRowCount; ++id) {
    for (int lang = 0; lang < UI_LANG_COUNT; ++lang) {
      const char *s = kRows[id].text[lang];
      TEST_ASSERT_NOT_NULL_MESSAGE(s, kRows[id].id);
      TEST_ASSERT_TRUE_MESSAGE(s[0] != '\0', kRows[id].id);
      // What the screen gets is that very text, not a fallback.
      TEST_ASSERT_EQUAL_STRING_MESSAGE(
          s, UI_StrIn(static_cast<ui_str_id_t>(id), static_cast<ui_lang_t>(lang)), kRows[id].id);
    }
  }
}

void test_ascii_only(void)
{
  // The fonts of the display hold ASCII 32..126 only (A3 of the plan); a
  // line break is allowed, LVGL splits labels on it.
  for (int id = 0; id < kRowCount; ++id) {
    for (int lang = 0; lang < UI_LANG_COUNT; ++lang) {
      for (const char *c = kRows[id].text[lang]; *c != '\0'; ++c) {
        const unsigned char u = static_cast<unsigned char>(*c);
        TEST_ASSERT_TRUE_MESSAGE(u == '\n' || (u >= 0x20 && u <= 0x7E), kRows[id].id);
      }
    }
  }
}

void test_buffer_sizes_hold_every_language(void)
{
  for (int id = 0; id < kRowCount; ++id) {
    const unsigned need = UI_StrBufBytes(static_cast<ui_str_id_t>(id));
    unsigned longest    = 0;
    for (int lang = 0; lang < UI_LANG_COUNT; ++lang) {
      const unsigned n = static_cast<unsigned>(strlen(kRows[id].text[lang]));
      TEST_ASSERT_TRUE_MESSAGE(n + 1u <= need, kRows[id].id);
      if (n > longest) {
        longest = n;
      }
    }
    TEST_ASSERT_EQUAL_UINT_MESSAGE(longest + 1u, need, kRows[id].id);
  }
  // Usable as an array size, as the screens do.
  char buf[UI_StrBufBytes(STR_TEMPERATURE)];
  TEST_ASSERT_EQUAL_UINT(sizeof("TEMPERATURE"), sizeof(buf));
}

void test_fallbacks(void)
{
  // An unknown language falls back on English; an unknown id gives "".
  TEST_ASSERT_EQUAL_STRING(UI_StrIn(STR_HUMIDITY, LANG_EN),
                           UI_StrIn(STR_HUMIDITY, static_cast<ui_lang_t>(9)));
  TEST_ASSERT_EQUAL_STRING("", UI_StrIn(static_cast<ui_str_id_t>(UI_STR_COUNT), LANG_ES));
  TEST_ASSERT_EQUAL_STRING("HUMEDAD", UI_StrIn(STR_HUMIDITY, LANG_ES));
  TEST_ASSERT_EQUAL_STRING("HUMIDADE", UI_StrIn(STR_HUMIDITY, LANG_PT));
  // The active language starts as the fallback, English.
  TEST_ASSERT_EQUAL_INT(UI_LANG_FALLBACK, g_lang);
  TEST_ASSERT_EQUAL_STRING("HUMIDITY", TR(STR_HUMIDITY));
  g_lang = LANG_FR;
  TEST_ASSERT_EQUAL_STRING("HUMIDITE", TR(STR_HUMIDITY));
  g_lang = UI_LANG_FALLBACK;
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_languages_follow_the_protocol_order);
  RUN_TEST(test_four_languages_complete);
  RUN_TEST(test_ascii_only);
  RUN_TEST(test_buffer_sizes_hold_every_language);
  RUN_TEST(test_fallbacks);
  return UNITY_END();
}
