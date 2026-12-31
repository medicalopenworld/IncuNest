// SIM ACT y Red GSM en ambar con el equipo por WiFi (fabrica, 2026-12-29).
// Ver modules/factory_test/sim_act_policy.h.

#include <unity.h>

#include "modules/factory_test/sim_act_policy.h"

static const uint32_t kApiTimeout = 80000u;
static const uint32_t kNetTimeout = 30000u;

void setUp(void) {}
void tearDown(void) {}

// SIM de Onomondo leida, equipo por WiFi, build del flasher (sin clave).
static SimActInputs flasher_build(void) {
  SimActInputs in = {};
  in.iccid_known = true;
  in.is_onomondo = true;
  in.api_available = false;
  in.api = SIM_ACT_API_IDLE;
  in.wifi = true;
  in.timeout_ms = kApiTimeout;
  return in;
}

static SimActInputs key_build(void) {
  SimActInputs in = flasher_build();
  in.api_available = true;
  return in;
}

// --- El caso de fabrica ---------------------------------------------------

static void test_sin_clave_y_ya_activada_es_pass(void) {
  SimActInputs in = flasher_build();
  in.known_active = true;
  TEST_ASSERT_EQUAL(SIM_ACT_PASS_KNOWN, sim_act_decide(&in));
  in.wifi = false;
  TEST_ASSERT_EQUAL(SIM_ACT_PASS_KNOWN, sim_act_decide(&in));
}

static void test_sin_clave_y_sin_prueba_nunca_es_verde(void) {
  SimActInputs in = flasher_build();
  for (int wifi = 0; wifi <= 1; ++wifi) {
    in.wifi = wifi != 0;
    in.elapsed_ms = 0;
    TEST_ASSERT_EQUAL(SIM_ACT_WAIT, sim_act_decide(&in));
    in.elapsed_ms = SIM_ACT_EVIDENCE_TIMEOUT_MS - 1;
    TEST_ASSERT_EQUAL(SIM_ACT_WAIT, sim_act_decide(&in));
    in.elapsed_ms = SIM_ACT_EVIDENCE_TIMEOUT_MS;
    TEST_ASSERT_EQUAL(SIM_ACT_WARN_UNCONFIRMED, sim_act_decide(&in));
  }
}

// El modem abre la sesion de datos con el test en marcha.
static void test_la_prueba_puede_llegar_a_mitad_del_plazo(void) {
  SimActInputs in = flasher_build();
  in.elapsed_ms = 12000;
  TEST_ASSERT_EQUAL(SIM_ACT_WAIT, sim_act_decide(&in));
  in.known_active = true;
  in.elapsed_ms = 12250;
  TEST_ASSERT_EQUAL(SIM_ACT_PASS_KNOWN, sim_act_decide(&in));
}

// Un build sin clave no puede preguntar: no debe intentarlo.
static void test_sin_clave_no_se_pregunta_a_la_api(void) {
  SimActInputs in = flasher_build();
  for (uint32_t t = 0; t <= kApiTimeout; t += 250) {
    in.elapsed_ms = t;
    TEST_ASSERT_NOT_EQUAL(SIM_ACT_ASK_API, sim_act_decide(&in));
  }
}

// --- Con clave: la API manda ----------------------------------------------

static void test_con_clave_y_wifi_se_pregunta_aunque_ya_conste(void) {
  SimActInputs in = key_build();
  TEST_ASSERT_EQUAL(SIM_ACT_ASK_API, sim_act_decide(&in));
  in.known_active = true;
  TEST_ASSERT_EQUAL(SIM_ACT_ASK_API, sim_act_decide(&in));
}

static void test_la_api_confirma(void) {
  SimActInputs in = key_build();
  in.api = SIM_ACT_API_ACTIVE;
  TEST_ASSERT_EQUAL(SIM_ACT_PASS_API, sim_act_decide(&in));
}

static void test_un_rechazo_de_la_api_manda_sobre_lo_que_conste(void) {
  SimActInputs in = key_build();
  in.api = SIM_ACT_API_REJECTED;
  TEST_ASSERT_EQUAL(SIM_ACT_FAIL_API, sim_act_decide(&in));
  in.known_active = true;
  TEST_ASSERT_EQUAL(SIM_ACT_FAIL_API, sim_act_decide(&in));
  in.elapsed_ms = kApiTimeout;
  TEST_ASSERT_EQUAL(SIM_ACT_FAIL_API, sim_act_decide(&in));
}

static void test_api_sin_respuesta(void) {
  SimActInputs in = key_build();
  in.api = SIM_ACT_API_UNREACHABLE;
  TEST_ASSERT_EQUAL(SIM_ACT_WARN_API, sim_act_decide(&in));
  in.known_active = true;
  TEST_ASSERT_EQUAL(SIM_ACT_PASS_KNOWN, sim_act_decide(&in));
}

// Con la peticion en vuelo se espera, aunque ya conste: puede ser un rechazo.
static void test_con_la_peticion_en_vuelo_se_espera(void) {
  SimActInputs in = key_build();
  in.api = SIM_ACT_API_RUNNING;
  in.known_active = true;
  in.elapsed_ms = kApiTimeout - 1;
  TEST_ASSERT_EQUAL(SIM_ACT_WAIT, sim_act_decide(&in));
  in.elapsed_ms = kApiTimeout;
  TEST_ASSERT_EQUAL(SIM_ACT_PASS_KNOWN, sim_act_decide(&in));
  in.known_active = false;
  TEST_ASSERT_EQUAL(SIM_ACT_WARN_NO_ANSWER, sim_act_decide(&in));
}

static void test_con_clave_y_sin_wifi(void) {
  SimActInputs in = key_build();
  in.wifi = false;
  in.known_active = true;
  in.elapsed_ms = SIM_ACT_EVIDENCE_TIMEOUT_MS - 1;
  TEST_ASSERT_EQUAL(SIM_ACT_WAIT, sim_act_decide(&in));
  in.elapsed_ms = SIM_ACT_EVIDENCE_TIMEOUT_MS;
  TEST_ASSERT_EQUAL(SIM_ACT_PASS_KNOWN, sim_act_decide(&in));
  in.known_active = false;
  TEST_ASSERT_EQUAL(SIM_ACT_WAIT, sim_act_decide(&in));
  in.elapsed_ms = kApiTimeout;
  TEST_ASSERT_EQUAL(SIM_ACT_WARN_NO_WIFI, sim_act_decide(&in));
}

// --- SIM ausente, de otro operador o sin leer -------------------------------

static void test_sin_sim_y_otra_sim_se_omiten(void) {
  SimActInputs in = flasher_build();
  in.known_active = true;
  in.is_onomondo = false;
  TEST_ASSERT_EQUAL(SIM_ACT_SKIP_OTHER_SIM, sim_act_decide(&in));
  in.sim_failed = true;
  TEST_ASSERT_EQUAL(SIM_ACT_SKIP_NO_SIM, sim_act_decide(&in));
}

static void test_sin_iccid_no_se_decide_nada(void) {
  SimActInputs in = key_build();
  in.iccid_known = false;
  in.is_onomondo = false;
  TEST_ASSERT_EQUAL(SIM_ACT_WAIT, sim_act_decide(&in));
  in.elapsed_ms = kApiTimeout;
  TEST_ASSERT_EQUAL(SIM_ACT_WARN_NO_ICCID, sim_act_decide(&in));
  in = flasher_build();
  in.iccid_known = false;
  in.is_onomondo = false;
  in.elapsed_ms = SIM_ACT_EVIDENCE_TIMEOUT_MS;
  TEST_ASSERT_EQUAL(SIM_ACT_WARN_NO_ICCID, sim_act_decide(&in));
}

// --- El recuerdo es de UNA SIM ----------------------------------------------

static void test_el_recuerdo_solo_vale_para_la_misma_sim(void) {
  TEST_ASSERT_TRUE(
      sim_iccid_matches("89457300000000000019", "89457300000000000019"));
  TEST_ASSERT_FALSE(
      sim_iccid_matches("89457300000000000019", "89457300000000000027"));
  // Un prefijo no es la misma SIM (firmwares viejos leian 19 digitos).
  TEST_ASSERT_FALSE(
      sim_iccid_matches("8945730000000000001", "89457300000000000019"));
}

static void test_sin_iccid_no_hay_recuerdo_que_valga(void) {
  TEST_ASSERT_FALSE(sim_iccid_matches("", ""));
  TEST_ASSERT_FALSE(sim_iccid_matches("", "89457300000000000019"));
  TEST_ASSERT_FALSE(sim_iccid_matches("89457300000000000019", ""));
  TEST_ASSERT_FALSE(sim_iccid_matches(nullptr, "89457300000000000019"));
  TEST_ASSERT_FALSE(sim_iccid_matches("89457300000000000019", nullptr));
}

// --- Red GSM ------------------------------------------------------------------

static void test_gsm_net_con_wifi_se_omite(void) {
  TEST_ASSERT_EQUAL(GSM_NET_SKIP_WIFI,
                    gsm_net_decide(false, true, false, 0, kNetTimeout));
  TEST_ASSERT_EQUAL(GSM_NET_SKIP_WIFI,
                    gsm_net_decide(false, true, true, 0, kNetTimeout));
}

static void test_gsm_net_la_wifi_entra_a_mitad_del_plazo(void) {
  TEST_ASSERT_EQUAL(GSM_NET_WAIT,
                    gsm_net_decide(false, false, false, 15000, kNetTimeout));
  TEST_ASSERT_EQUAL(GSM_NET_SKIP_WIFI,
                    gsm_net_decide(false, true, false, 15250, kNetTimeout));
  TEST_ASSERT_EQUAL(
      GSM_NET_SKIP_WIFI,
      gsm_net_decide(false, true, false, kNetTimeout, kNetTimeout));
}

static void test_gsm_net_sin_wifi_no_cambia(void) {
  TEST_ASSERT_EQUAL(GSM_NET_PASS,
                    gsm_net_decide(false, false, true, 0, kNetTimeout));
  TEST_ASSERT_EQUAL(
      GSM_NET_WARN_NO_NET,
      gsm_net_decide(false, false, false, kNetTimeout, kNetTimeout));
  TEST_ASSERT_EQUAL(GSM_NET_SKIP_NO_SIM,
                    gsm_net_decide(true, true, false, 0, kNetTimeout));
}

// --- Aviso del servidor (atributo compartido sim_state) ---------------------

static const char *const kSim = "89457300000000000015";

static void test_el_servidor_dice_que_esta_activa(void) {
  TEST_ASSERT_EQUAL(SIM_NOTICE_ACTIVE,
                    sim_notice_decide("active:89457300000000000015", kSim));
}

static void test_el_servidor_dice_que_se_dio_de_baja(void) {
  TEST_ASSERT_EQUAL(SIM_NOTICE_INACTIVE,
                    sim_notice_decide("inactive:89457300000000000015", kSim));
}

// Se cambio la SIM: el atributo sigue siendo el de la anterior.
static void test_un_aviso_de_otra_sim_no_vale(void) {
  TEST_ASSERT_EQUAL(SIM_NOTICE_IGNORE,
                    sim_notice_decide("active:89457300000000000023", kSim));
  TEST_ASSERT_EQUAL(SIM_NOTICE_IGNORE,
                    sim_notice_decide("inactive:89457300000000000023", kSim));
}

// El aviso puede llegar antes de que el modem lea la SIM.
static void test_sin_iccid_el_aviso_espera(void) {
  TEST_ASSERT_EQUAL(SIM_NOTICE_WAIT,
                    sim_notice_decide("active:89457300000000000015", ""));
  TEST_ASSERT_EQUAL(SIM_NOTICE_WAIT,
                    sim_notice_decide("active:89457300000000000015", nullptr));
}

static void test_un_aviso_mal_formado_se_ignora(void) {
  const char *const malos[] = {"",
                               "active",
                               "active:",
                               "89457300000000000015",
                               "activa:89457300000000000015",
                               "active:8945730000000000001",
                               "active:894573000000000000150"};
  for (const char *m : malos) {
    TEST_ASSERT_EQUAL_MESSAGE(SIM_NOTICE_IGNORE, sim_notice_decide(m, kSim), m);
  }
  TEST_ASSERT_EQUAL(SIM_NOTICE_IGNORE, sim_notice_decide(nullptr, kSim));
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_sin_clave_y_ya_activada_es_pass);
  RUN_TEST(test_sin_clave_y_sin_prueba_nunca_es_verde);
  RUN_TEST(test_la_prueba_puede_llegar_a_mitad_del_plazo);
  RUN_TEST(test_sin_clave_no_se_pregunta_a_la_api);
  RUN_TEST(test_con_clave_y_wifi_se_pregunta_aunque_ya_conste);
  RUN_TEST(test_la_api_confirma);
  RUN_TEST(test_un_rechazo_de_la_api_manda_sobre_lo_que_conste);
  RUN_TEST(test_api_sin_respuesta);
  RUN_TEST(test_con_la_peticion_en_vuelo_se_espera);
  RUN_TEST(test_con_clave_y_sin_wifi);
  RUN_TEST(test_sin_sim_y_otra_sim_se_omiten);
  RUN_TEST(test_sin_iccid_no_se_decide_nada);
  RUN_TEST(test_el_recuerdo_solo_vale_para_la_misma_sim);
  RUN_TEST(test_sin_iccid_no_hay_recuerdo_que_valga);
  RUN_TEST(test_gsm_net_con_wifi_se_omite);
  RUN_TEST(test_gsm_net_la_wifi_entra_a_mitad_del_plazo);
  RUN_TEST(test_gsm_net_sin_wifi_no_cambia);
  RUN_TEST(test_el_servidor_dice_que_esta_activa);
  RUN_TEST(test_el_servidor_dice_que_se_dio_de_baja);
  RUN_TEST(test_un_aviso_de_otra_sim_no_vale);
  RUN_TEST(test_sin_iccid_el_aviso_espera);
  RUN_TEST(test_un_aviso_mal_formado_se_ignora);
  return UNITY_END();
}
