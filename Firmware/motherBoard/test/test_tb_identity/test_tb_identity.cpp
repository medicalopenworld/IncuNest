// Identidad unica en ThingsBoard entre WiFi y GPRS (modules/comm/tb_identity).
//
// Lo que se protege: que una placa ya dada de alta por un transporte no vuelva a
// pedir el alta por el otro. El servidor rechaza el nombre repetido y el
// firmware reintenta como IncuNest-<sn>_1, un dispositivo gemelo que se queda
// con el resto de los datos (IncuNest-392, 2026-12-31).

#include <set>
#include <string>
#include <unity.h>

#include "modules/comm/tb_identity.h"

static TbIdentity id;

// Servidor con ALLOW_CREATE_NEW_DEVICES: crea el nombre o lo rechaza si existe.
static std::set<std::string> devices;

// Un transporte tal como lo recorren GPRSPost() y WIFI_TB_OTA().
struct Link {
  TbLink link;
  bool provisioned;
  bool sent;
  int retries;
  std::string requested;
  std::string token;

  explicit Link(TbLink l)
      : link(l), provisioned(false), sent(false), retries(0) {}

  // Una vuelta de la tarea con el enlace levantado.
  void step(uint32_t now) {
    if (provisioned) return;
    const char *known = tb_identity_token(&id);
    if (known) {
      token = known;
      provisioned = true;
      return;
    }
    if (sent || !tb_identity_claim(&id, link, now)) return;
    requested = "IncuNest-392";
    if (retries > 0) requested += "_" + std::to_string(retries);
    sent = true;
  }

  // Llega la respuesta del servidor a la peticion en vuelo.
  void response() {
    if (!devices.insert(requested).second) {
      retries++;
      sent = false;
      tb_identity_release(&id, link);
      return;
    }
    const std::string granted = "token-de-" + requested;
    tb_identity_commit(&id, granted.c_str());
    const char *known = tb_identity_token(&id);
    token = known ? known : granted;
    provisioned = true;
  }

  // Vueltas hasta quedar dado de alta, con respuesta inmediata del servidor.
  void run(uint32_t now) {
    for (int i = 0; i < 5 && !provisioned; i++) {
      step(now);
      if (sent && !provisioned) response();
    }
  }
};

void setUp(void) {
  id = TbIdentity();
  devices.clear();
}
void tearDown(void) {}

// --- el fallo de campo, en los dos sentidos ---

static void handover(TbLink first, TbLink second) {
  Link a(first), b(second);
  a.run(1000);
  TEST_ASSERT_TRUE(a.provisioned);
  b.run(1370000);
  TEST_ASSERT_TRUE(b.provisioned);
  TEST_ASSERT_EQUAL_UINT32(1, devices.size());
  TEST_ASSERT_EQUAL_STRING("token-de-IncuNest-392", a.token.c_str());
  TEST_ASSERT_EQUAL_STRING(a.token.c_str(), b.token.c_str());
}

void test_registered_over_wifi_then_gprs_keeps_the_same_device(void) {
  handover(TB_LINK_WIFI, TB_LINK_GPRS);
}

void test_registered_over_gprs_then_wifi_keeps_the_same_device(void) {
  handover(TB_LINK_GPRS, TB_LINK_WIFI);
}

// --- las dos a la vez ---

static void simultaneous(TbLink first, TbLink second) {
  Link a(first), b(second);
  a.step(1000); // peticion en vuelo
  b.step(1001);
  TEST_ASSERT_TRUE(a.sent);
  TEST_ASSERT_FALSE(b.sent);
  a.response();
  b.run(1500);
  TEST_ASSERT_TRUE(b.provisioned);
  TEST_ASSERT_EQUAL_UINT32(1, devices.size());
  TEST_ASSERT_EQUAL_STRING(a.token.c_str(), b.token.c_str());
}

void test_gprs_waits_for_a_wifi_request_in_flight(void) {
  simultaneous(TB_LINK_WIFI, TB_LINK_GPRS);
}

void test_wifi_waits_for_a_gprs_request_in_flight(void) {
  simultaneous(TB_LINK_GPRS, TB_LINK_WIFI);
}

// Un nombre repetido de verdad (placa regrabada sin NVS) sigue acabando en _1,
// pero en UN solo _1 para los dos transportes.
void test_a_taken_name_still_retries_with_a_suffix_only_once(void) {
  devices.insert("IncuNest-392");
  Link wifi(TB_LINK_WIFI), gprs(TB_LINK_GPRS);
  wifi.run(1000);
  gprs.run(2000);
  TEST_ASSERT_EQUAL_UINT32(2, devices.size());
  TEST_ASSERT_EQUAL_STRING("token-de-IncuNest-392_1", wifi.token.c_str());
  TEST_ASSERT_EQUAL_STRING(wifi.token.c_str(), gprs.token.c_str());
}

// --- turno ---

void test_a_lost_answer_does_not_block_the_other_link_forever(void) {
  TEST_ASSERT_TRUE(tb_identity_claim(&id, TB_LINK_WIFI, 1000));
  TEST_ASSERT_FALSE(tb_identity_claim(&id, TB_LINK_GPRS,
                                      1000 + TB_IDENTITY_CLAIM_TIMEOUT_MS - 1));
  TEST_ASSERT_TRUE(tb_identity_claim(&id, TB_LINK_GPRS,
                                     1000 + TB_IDENTITY_CLAIM_TIMEOUT_MS));
  // Y ahora es el primero el que espera.
  TEST_ASSERT_FALSE(tb_identity_claim(&id, TB_LINK_WIFI,
                                      1000 + TB_IDENTITY_CLAIM_TIMEOUT_MS + 1));
}

void test_the_timeout_survives_the_millis_wrap(void) {
  const uint32_t start = 0xFFFFFF00u;
  TEST_ASSERT_TRUE(tb_identity_claim(&id, TB_LINK_WIFI, start));
  TEST_ASSERT_FALSE(tb_identity_claim(&id, TB_LINK_GPRS, start + 1000));
  TEST_ASSERT_TRUE(tb_identity_claim(&id, TB_LINK_GPRS,
                                     start + TB_IDENTITY_CLAIM_TIMEOUT_MS));
}

// Se renueva justo antes de enviar: la conexion previa puede tardar.
void test_the_owner_renews_its_turn(void) {
  TEST_ASSERT_TRUE(tb_identity_claim(&id, TB_LINK_GPRS, 0));
  TEST_ASSERT_TRUE(tb_identity_claim(&id, TB_LINK_GPRS, 50000));
  TEST_ASSERT_FALSE(tb_identity_claim(&id, TB_LINK_WIFI, 70000));
  TEST_ASSERT_TRUE(tb_identity_claim(&id, TB_LINK_WIFI, 110000));
}

void test_only_the_owner_releases_the_turn(void) {
  TEST_ASSERT_TRUE(tb_identity_claim(&id, TB_LINK_WIFI, 0));
  tb_identity_release(&id, TB_LINK_GPRS);
  TEST_ASSERT_FALSE(tb_identity_claim(&id, TB_LINK_GPRS, 1));
  tb_identity_release(&id, TB_LINK_WIFI);
  TEST_ASSERT_TRUE(tb_identity_claim(&id, TB_LINK_GPRS, 2));
}

void test_in_flight_only_for_the_owner_and_until_it_expires(void) {
  TEST_ASSERT_FALSE(tb_identity_in_flight(&id, TB_LINK_WIFI, 0));
  TEST_ASSERT_TRUE(tb_identity_claim(&id, TB_LINK_GPRS, 100));
  TEST_ASSERT_TRUE(tb_identity_in_flight(&id, TB_LINK_GPRS, 200));
  TEST_ASSERT_FALSE(tb_identity_in_flight(&id, TB_LINK_WIFI, 200));
  TEST_ASSERT_FALSE(tb_identity_in_flight(&id, TB_LINK_GPRS,
                                          100 + TB_IDENTITY_CLAIM_TIMEOUT_MS));
  TEST_ASSERT_EQUAL(TB_COMMIT_NEW, tb_identity_commit(&id, "abc"));
  TEST_ASSERT_FALSE(tb_identity_in_flight(&id, TB_LINK_GPRS, 200));
}

// --- token ---

void test_no_turn_once_there_is_a_token(void) {
  TEST_ASSERT_NULL(tb_identity_token(&id));
  TEST_ASSERT_EQUAL(TB_COMMIT_NEW, tb_identity_commit(&id, "desde-nvs"));
  TEST_ASSERT_FALSE(tb_identity_claim(&id, TB_LINK_WIFI, 0));
  TEST_ASSERT_FALSE(tb_identity_claim(&id, TB_LINK_GPRS, 0));
}

// Respuesta tardia: el turno caduco, el otro ya consiguio token.
void test_the_first_token_is_never_overwritten(void) {
  TEST_ASSERT_EQUAL(TB_COMMIT_NEW, tb_identity_commit(&id, "primero"));
  TEST_ASSERT_EQUAL(TB_COMMIT_KEPT, tb_identity_commit(&id, "segundo"));
  TEST_ASSERT_EQUAL_STRING("primero", tb_identity_token(&id));
}

void test_an_empty_or_oversized_token_is_refused_whole(void) {
  const std::string fits(TB_IDENTITY_TOKEN_MAX, 'x');
  const std::string tooLong(TB_IDENTITY_TOKEN_MAX + 1, 'x');
  TEST_ASSERT_EQUAL(TB_COMMIT_INVALID, tb_identity_commit(&id, nullptr));
  TEST_ASSERT_EQUAL(TB_COMMIT_INVALID, tb_identity_commit(&id, ""));
  TEST_ASSERT_EQUAL(TB_COMMIT_INVALID,
                    tb_identity_commit(&id, tooLong.c_str()));
  TEST_ASSERT_NULL(tb_identity_token(&id));
  TEST_ASSERT_EQUAL(TB_COMMIT_NEW, tb_identity_commit(&id, fits.c_str()));
  TEST_ASSERT_EQUAL_STRING(fits.c_str(), tb_identity_token(&id));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_registered_over_wifi_then_gprs_keeps_the_same_device);
  RUN_TEST(test_registered_over_gprs_then_wifi_keeps_the_same_device);
  RUN_TEST(test_gprs_waits_for_a_wifi_request_in_flight);
  RUN_TEST(test_wifi_waits_for_a_gprs_request_in_flight);
  RUN_TEST(test_a_taken_name_still_retries_with_a_suffix_only_once);
  RUN_TEST(test_a_lost_answer_does_not_block_the_other_link_forever);
  RUN_TEST(test_the_timeout_survives_the_millis_wrap);
  RUN_TEST(test_the_owner_renews_its_turn);
  RUN_TEST(test_only_the_owner_releases_the_turn);
  RUN_TEST(test_in_flight_only_for_the_owner_and_until_it_expires);
  RUN_TEST(test_no_turn_once_there_is_a_token);
  RUN_TEST(test_the_first_token_is_never_overwritten);
  RUN_TEST(test_an_empty_or_oversized_token_is_refused_whole);
  return UNITY_END();
}
