// Pareja de sensores de aire de la V19 (ALARM_AIR_SENSORS_CHECK).
#include <unity.h>

#include "modules/control/air_pair_check.h"

void setUp(void) {}
void tearDown(void) {}

// Una muestra por segundo en [from, to], como la tarea de sensores.
static void feed(AirPairCheck *c, uint8_t used, float spread, uint32_t from,
                 uint32_t to) {
  for (uint32_t t = from; t <= to; t += 1000u)
    air_pair_check_sample(c, used, spread, t);
}

void test_dos_que_coinciden_no_avisan(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 2, 0.3f, 1000, 120000);
  TEST_ASSERT_FALSE(air_pair_check_condition(&c, 120000));
}

void test_discrepancia_sostenida_avisa_y_no_antes(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 2, 1.6f, 1000, 30000);
  TEST_ASSERT_FALSE(air_pair_check_condition(&c, 30000));
  air_pair_check_sample(&c, 2, 1.6f, 31000);
  TEST_ASSERT_TRUE(air_pair_check_condition(&c, 31000));
}

void test_una_discrepancia_pasajera_no_avisa(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 2, 1.6f, 1000, 20000);
  feed(&c, 2, 0.2f, 21000, 22000);
  feed(&c, 2, 1.6f, 23000, 45000);
  TEST_ASSERT_FALSE(air_pair_check_condition(&c, 45000));
}

void test_quedarse_con_un_solo_sensor_avisa(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 1, 0.0f, 1000, 31000);
  TEST_ASSERT_TRUE(air_pair_check_condition(&c, 31000));
}

// Discrepan y se cae uno: puede haberse caido el bueno.
void test_perder_uno_no_retira_el_aviso(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 2, 5.0f, 1000, 31000);
  feed(&c, 1, 0.0f, 32000, 120000);
  TEST_ASSERT_TRUE(air_pair_check_condition(&c, 120000));
}

void test_se_retira_al_volver_a_coincidir(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 2, 1.6f, 1000, 31000);
  feed(&c, 2, 0.5f, 32000, 61000);
  TEST_ASSERT_TRUE(air_pair_check_condition(&c, 61000));
  air_pair_check_sample(&c, 2, 0.5f, 62000);
  TEST_ASSERT_FALSE(air_pair_check_condition(&c, 62000));
}

void test_en_la_banda_de_histeresis_no_cambia(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 2, 1.6f, 1000, 31000);
  feed(&c, 2, 1.4f, 32000, 120000);
  TEST_ASSERT_TRUE(air_pair_check_condition(&c, 120000));

  AirPairCheck d = AIR_PAIR_CHECK_INITIALIZER;
  feed(&d, 2, 1.4f, 1000, 120000);
  TEST_ASSERT_FALSE(air_pair_check_condition(&d, 120000));
}

// En banco (2027-01-01) los dos sensores sanos llegan a diferir 1,2 C en
// reposo, sin ventilador.
void test_la_diferencia_normal_en_reposo_no_avisa(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 2, 1.2f, 1000, 120000);
  TEST_ASSERT_FALSE(air_pair_check_condition(&c, 120000));
}

void test_se_retira_aunque_quede_la_diferencia_de_reposo(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 2, 1.6f, 1000, 31000);
  feed(&c, 2, 1.1f, 32000, 62000);
  TEST_ASSERT_FALSE(air_pair_check_condition(&c, 62000));
}

void test_con_tres_sensores_no_avisa(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 3, 5.0f, 1000, 120000);
  TEST_ASSERT_FALSE(air_pair_check_condition(&c, 120000));
}

void test_sin_muestras_se_retira_y_empieza_de_cero(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  feed(&c, 2, 1.6f, 1000, 31000);
  TEST_ASSERT_TRUE(air_pair_check_condition(&c, 31000 + AIR_PAIR_STALE_MS));
  TEST_ASSERT_FALSE(air_pair_check_condition(&c, 31001 + AIR_PAIR_STALE_MS));
  air_pair_check_sample(&c, 2, 1.6f, 60000);
  TEST_ASSERT_FALSE(air_pair_check_condition(&c, 60000));
}

void test_aguanta_el_desborde_de_millis(void) {
  AirPairCheck c = AIR_PAIR_CHECK_INITIALIZER;
  const uint32_t t0 = 0xFFFFFFFFu - 10000u;
  for (uint32_t i = 0; i <= 30; ++i)
    air_pair_check_sample(&c, 2, 1.6f, t0 + i * 1000u);
  TEST_ASSERT_TRUE(air_pair_check_condition(&c, t0 + 30000u));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_dos_que_coinciden_no_avisan);
  RUN_TEST(test_discrepancia_sostenida_avisa_y_no_antes);
  RUN_TEST(test_una_discrepancia_pasajera_no_avisa);
  RUN_TEST(test_quedarse_con_un_solo_sensor_avisa);
  RUN_TEST(test_perder_uno_no_retira_el_aviso);
  RUN_TEST(test_se_retira_al_volver_a_coincidir);
  RUN_TEST(test_en_la_banda_de_histeresis_no_cambia);
  RUN_TEST(test_la_diferencia_normal_en_reposo_no_avisa);
  RUN_TEST(test_se_retira_aunque_quede_la_diferencia_de_reposo);
  RUN_TEST(test_con_tres_sensores_no_avisa);
  RUN_TEST(test_sin_muestras_se_retira_y_empieza_de_cero);
  RUN_TEST(test_aguanta_el_desborde_de_millis);
  return UNITY_END();
}
