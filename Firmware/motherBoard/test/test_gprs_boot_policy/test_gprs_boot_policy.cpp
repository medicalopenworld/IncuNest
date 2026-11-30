// Regresion del 2G perdido tras un reinicio deliberado (campo, unidad 353,
// 2026-11-27: RPC `restart` por 2G para aplicar 18.68.2 y tres dias sin
// conexion hasta apagarla a mano).
//
// Ver modules/comm/gprs_boot_policy.h para el relato completo.

#include <unity.h>

#include "modules/comm/gprs_boot_policy.h"

void setUp(void) {}
void tearDown(void) {}

// El caso del campo: el RPC `restart`, la subida por WiFi y el heap critico
// acaban todos en ESP.restart() -> ESP_RST_SW.
static void test_un_reinicio_por_software_no_apaga_el_2g(void) {
  TEST_ASSERT_FALSE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_SW));
}

static void test_un_encendido_normal_no_apaga_el_2g(void) {
  TEST_ASSERT_FALSE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_POWERON));
  TEST_ASSERT_FALSE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_EXT));
}

// Las caidas siguen apagando el 2G en esa sesion: si las provoca la tarea GPRS,
// volver a ejecutarla seria un bucle de reinicios de la incubadora.
static void test_un_panic_apaga_el_2g(void) {
  TEST_ASSERT_TRUE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_PANIC));
}

static void test_los_watchdogs_apagan_el_2g(void) {
  TEST_ASSERT_TRUE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_INT_WDT));
  TEST_ASSERT_TRUE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_TASK_WDT));
  TEST_ASSERT_TRUE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_WDT));
}

// Fuera del conjunto de caidas de siempre: no cambia respecto a antes.
static void test_brownout_y_otros_no_apagan_el_2g(void) {
  TEST_ASSERT_FALSE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_BROWNOUT));
  TEST_ASSERT_FALSE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_DEEPSLEEP));
  TEST_ASSERT_FALSE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_SDIO));
  TEST_ASSERT_FALSE(gprs_boot_policy_disable_gprs(GPRS_BOOT_RST_UNKNOWN));
}

// Motivos que el IDF pueda anadir mas adelante (USB, JTAG, eFuse...): ante la
// duda, se conserva el enlace remoto.
static void test_un_motivo_desconocido_no_apaga_el_2g(void) {
  TEST_ASSERT_FALSE(gprs_boot_policy_disable_gprs(11));
  TEST_ASSERT_FALSE(gprs_boot_policy_disable_gprs(-1));
  TEST_ASSERT_FALSE(gprs_boot_policy_disable_gprs(1000));
}

// La copia del enum tiene que seguir el orden de esp_reset_reason_t. Los
// valores de PANIC (4) y TASK_WDT (6) estan confirmados en campo
// (known_issues #13 y #14); GPRS.cpp lo comprueba ademas con static_assert.
static void test_los_valores_coinciden_con_esp_reset_reason(void) {
  TEST_ASSERT_EQUAL_INT(3, GPRS_BOOT_RST_SW);
  TEST_ASSERT_EQUAL_INT(4, GPRS_BOOT_RST_PANIC);
  TEST_ASSERT_EQUAL_INT(6, GPRS_BOOT_RST_TASK_WDT);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_un_reinicio_por_software_no_apaga_el_2g);
  RUN_TEST(test_un_encendido_normal_no_apaga_el_2g);
  RUN_TEST(test_un_panic_apaga_el_2g);
  RUN_TEST(test_los_watchdogs_apagan_el_2g);
  RUN_TEST(test_brownout_y_otros_no_apagan_el_2g);
  RUN_TEST(test_un_motivo_desconocido_no_apaga_el_2g);
  RUN_TEST(test_los_valores_coinciden_con_esp_reset_reason);
  return UNITY_END();
}
