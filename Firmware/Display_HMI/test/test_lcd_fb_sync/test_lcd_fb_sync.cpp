// Zonas sucias entre los dos framebuffers (drivers/lcd_fb_sync). El fallo que
// importa es copiar de menos: deja pixeles viejos en pantalla.
#include <string.h>
#include <unity.h>

#include "drivers/lcd_fb_sync.h"

static LcdDirtyList l;
void setUp(void) { lcd_dirty_clear(&l); }
void tearDown(void) {}

static bool covered(int x, int y) {
  for (int i = 0; i < l.n; i++)
    if (lcd_rect_contains(l.r[i],
                          {(int16_t)x, (int16_t)y, (int16_t)x, (int16_t)y}))
      return true;
  return false;
}

static void test_contains(void) {
  TEST_ASSERT_TRUE(lcd_rect_contains({0, 0, 799, 479}, {0, 0, 799, 479}));
  TEST_ASSERT_TRUE(lcd_rect_contains({0, 0, 799, 479}, {10, 10, 20, 20}));
  TEST_ASSERT_FALSE(lcd_rect_contains({10, 10, 20, 20}, {10, 10, 21, 20}));
  TEST_ASSERT_FALSE(lcd_rect_contains({10, 10, 20, 20}, {9, 10, 20, 20}));
}

// Un repintado completo llega en 16 tiras de 30 lineas: una sola zona.
static void test_full_screen_strips_merge(void) {
  for (int16_t y = 0; y < 480; y += 30)
    lcd_dirty_add(&l, {0, y, 799, (int16_t)(y + 29)});
  TEST_ASSERT_EQUAL_INT(1, l.n);
  TEST_ASSERT_EQUAL_INT(0, l.r[0].y1);
  TEST_ASSERT_EQUAL_INT(479, l.r[0].y2);
}

static void test_separate_areas_stay_separate(void) {
  lcd_dirty_add(&l, {0, 0, 99, 29});
  lcd_dirty_add(&l, {0, 40, 99, 69});    // mismas columnas, no contigua
  lcd_dirty_add(&l, {200, 30, 299, 59}); // contigua en Y, otras columnas
  TEST_ASSERT_EQUAL_INT(3, l.n);
  TEST_ASSERT_FALSE(covered(50, 35));
}

static void test_contained_is_ignored(void) {
  lcd_dirty_add(&l, {0, 0, 799, 479});
  lcd_dirty_add(&l, {5, 5, 10, 10});
  TEST_ASSERT_EQUAL_INT(1, l.n);
}

// Con la lista llena se copia de mas, nunca de menos.
static void test_overflow_covers_everything(void) {
  for (int i = 0; i < LCD_DIRTY_MAX + 8; i++) {
    const int16_t x = (int16_t)((i % 8) * 100), y = (int16_t)((i / 8) * 80);
    lcd_dirty_add(&l, {x, y, (int16_t)(x + 9), (int16_t)(y + 9)});
    TEST_ASSERT_TRUE(l.n <= LCD_DIRTY_MAX);
  }
  for (int i = 0; i < LCD_DIRTY_MAX + 8; i++)
    TEST_ASSERT_TRUE(covered((i % 8) * 100 + 9, (i / 8) * 80 + 9));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_contains);
  RUN_TEST(test_full_screen_strips_merge);
  RUN_TEST(test_separate_areas_stay_separate);
  RUN_TEST(test_contained_is_ignored);
  RUN_TEST(test_overflow_covers_everything);
  return UNITY_END();
}
