// Guarda y secuencia del reinicio remoto (RPC `restart`) de motherBoard +
// display. Ver modules/control/remote_restart_policy.h.

#include <string.h>
#include <unity.h>

#include "control_types.h"
#include "modules/control/remote_restart_policy.h"

static RemoteRestartState st;

void setUp(void) {
  memset(&st, 0, sizeof(st));
  st.actuation = ACTUATION_OFF;
}
void tearDown(void) {}

static void test_sin_tratamiento_se_permite(void) {
  TEST_ASSERT_EQUAL(REMOTE_RESTART_OK, remote_restart_check(&st));
  TEST_ASSERT_EQUAL_STRING("", remote_restart_reason(REMOTE_RESTART_OK));
}

static void test_control_de_temperatura_lo_niega(void) {
  st.actuation = ACTUATION_TEMPERATURE;
  TEST_ASSERT_EQUAL(REMOTE_RESTART_REFUSED_TEMPERATURE_CONTROL,
                    remote_restart_check(&st));
  TEST_ASSERT_EQUAL_STRING(
      "temperature_control_active",
      remote_restart_reason(REMOTE_RESTART_REFUSED_TEMPERATURE_CONTROL));
}

// El lazo vivo basta aunque el modo pedido diga OFF (y al reves): si divergen,
// la duda va del lado de no reiniciar.
static void test_el_lazo_vivo_basta_aunque_el_modo_diga_off(void) {
  st.temperature_control = true;
  TEST_ASSERT_EQUAL(REMOTE_RESTART_REFUSED_TEMPERATURE_CONTROL,
                    remote_restart_check(&st));
  st.temperature_control = false;
  st.humidity_control = true;
  TEST_ASSERT_EQUAL(REMOTE_RESTART_REFUSED_HUMIDITY_CONTROL,
                    remote_restart_check(&st));
}

static void test_control_de_humedad_lo_niega(void) {
  st.actuation = ACTUATION_HUMIDITY;
  TEST_ASSERT_EQUAL(REMOTE_RESTART_REFUSED_HUMIDITY_CONTROL,
                    remote_restart_check(&st));
  TEST_ASSERT_EQUAL_STRING(
      "humidity_control_active",
      remote_restart_reason(REMOTE_RESTART_REFUSED_HUMIDITY_CONTROL));
}

// Temperatura y humedad a la vez: se informa la temperatura (la primera).
static void test_temperatura_y_humedad_informa_temperatura(void) {
  st.actuation = ACTUATION_TEMP_AND_HUMIDITY;
  TEST_ASSERT_EQUAL(REMOTE_RESTART_REFUSED_TEMPERATURE_CONTROL,
                    remote_restart_check(&st));
}

static void test_fototerapia_lo_niega(void) {
  st.phototherapy = true;
  TEST_ASSERT_EQUAL(REMOTE_RESTART_REFUSED_PHOTOTHERAPY,
                    remote_restart_check(&st));
  TEST_ASSERT_EQUAL_STRING(
      "phototherapy_active",
      remote_restart_reason(REMOTE_RESTART_REFUSED_PHOTOTHERAPY));
}

static void test_un_modo_desconocido_lo_niega(void) {
  st.actuation = 7;
  TEST_ASSERT_NOT_EQUAL(REMOTE_RESTART_OK, remote_restart_check(&st));
}

static void test_test_de_fabrica_lo_niega(void) {
  st.factory_test_running = true;
  TEST_ASSERT_EQUAL(REMOTE_RESTART_REFUSED_FACTORY_TEST,
                    remote_restart_check(&st));
  TEST_ASSERT_EQUAL_STRING(
      "factory_test_running",
      remote_restart_reason(REMOTE_RESTART_REFUSED_FACTORY_TEST));
}

static void test_un_segundo_rpc_con_uno_en_marcha_se_niega(void) {
  st.restart_in_progress = true;
  TEST_ASSERT_EQUAL(REMOTE_RESTART_REFUSED_IN_PROGRESS,
                    remote_restart_check(&st));
  TEST_ASSERT_EQUAL_STRING(
      "restart_in_progress",
      remote_restart_reason(REMOTE_RESTART_REFUSED_IN_PROGRESS));
}

static void test_puntero_nulo_se_niega(void) {
  TEST_ASSERT_EQUAL(REMOTE_RESTART_REFUSED_INTERNAL,
                    remote_restart_check(NULL));
  TEST_ASSERT_EQUAL_STRING(
      "internal_error", remote_restart_reason(REMOTE_RESTART_REFUSED_INTERNAL));
  TEST_ASSERT_EQUAL_STRING("internal_error",
                           remote_restart_reason((RemoteRestartVerdict)99));
}

// Con el display contestando, nunca se corta su alimentacion.
static void test_con_ack_se_reinicia_la_placa(void) {
  TEST_ASSERT_EQUAL(REMOTE_RESTART_STEP_RESTART_BOARD,
                    remote_restart_after_hmi(true, true));
  TEST_ASSERT_EQUAL(REMOTE_RESTART_STEP_RESTART_BOARD,
                    remote_restart_after_hmi(true, false));
}

// V19: sin ACK se corta PWR_5V_EN. V18: no hay rail, solo la placa.
static void test_sin_ack_corta_el_rail_solo_si_existe(void) {
  TEST_ASSERT_EQUAL(REMOTE_RESTART_STEP_CUT_HMI_POWER,
                    remote_restart_after_hmi(false, true));
  TEST_ASSERT_EQUAL(REMOTE_RESTART_STEP_RESTART_BOARD,
                    remote_restart_after_hmi(false, false));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_sin_tratamiento_se_permite);
  RUN_TEST(test_control_de_temperatura_lo_niega);
  RUN_TEST(test_el_lazo_vivo_basta_aunque_el_modo_diga_off);
  RUN_TEST(test_control_de_humedad_lo_niega);
  RUN_TEST(test_temperatura_y_humedad_informa_temperatura);
  RUN_TEST(test_fototerapia_lo_niega);
  RUN_TEST(test_un_modo_desconocido_lo_niega);
  RUN_TEST(test_test_de_fabrica_lo_niega);
  RUN_TEST(test_un_segundo_rpc_con_uno_en_marcha_se_niega);
  RUN_TEST(test_puntero_nulo_se_niega);
  RUN_TEST(test_con_ack_se_reinicia_la_placa);
  RUN_TEST(test_sin_ack_corta_el_rail_solo_si_existe);
  return UNITY_END();
}
