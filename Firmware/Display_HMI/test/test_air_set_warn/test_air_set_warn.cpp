// Aviso de consigna de aire por encima de 37 C (solo V19).
#include <math.h>
#include <unity.h>

#include "modules/comm/air_set_warn.h"

void setUp(void) {}
void tearDown(void) {}

void test_avisa_por_encima_de_37(void) {
  TEST_ASSERT_TRUE(air_set_warn_active(19, true, 37.2));
  TEST_ASSERT_TRUE(air_set_warn_active(19, true, 39.0));
}

void test_a_37_justos_no_avisa(void) {
  TEST_ASSERT_FALSE(air_set_warn_active(19, true, 37.0));
  TEST_ASSERT_FALSE(air_set_warn_active(19, true, 32.0));
}

// Subiendo desde 30 con la flecha: el primer aviso es a 37,2, no antes.
void test_el_primer_aviso_con_la_flecha_es_a_37_2(void) {
  double set = 30.0;
  while (!air_set_warn_active(19, true, set) && set < 40.0) set += 0.2;
  TEST_ASSERT_TRUE(fabs(set - 37.2) < 0.01);
}

void test_sin_control_de_aire_no_avisa(void) {
  TEST_ASSERT_FALSE(air_set_warn_active(19, false, 38.0));
}

void test_las_demas_placas_no_cambian(void) {
  TEST_ASSERT_FALSE(air_set_warn_active(0, true, 38.0));
  TEST_ASSERT_FALSE(air_set_warn_active(17, true, 38.0));
  TEST_ASSERT_FALSE(air_set_warn_active(18, true, 38.0));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_avisa_por_encima_de_37);
  RUN_TEST(test_a_37_justos_no_avisa);
  RUN_TEST(test_el_primer_aviso_con_la_flecha_es_a_37_2);
  RUN_TEST(test_sin_control_de_aire_no_avisa);
  RUN_TEST(test_las_demas_placas_no_cambian);
  return UNITY_END();
}
