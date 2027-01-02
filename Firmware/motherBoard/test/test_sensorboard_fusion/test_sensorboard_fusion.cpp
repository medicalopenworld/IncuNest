#include <unity.h>

#include "modules/sensorboard_comm/sb_env_fusion.h"

void setUp(void) {}
void tearDown(void) {}

static SbFusion fuse_temp(bool v0, float t0, bool v1, float t1, bool v2,
                          float t2) {
  const bool valid[3] = {v0, v1, v2};
  const float value[3] = {t0, t1, t2};
  return sb_fuse(valid, value, SB_ENV_TEMP_MIN_C, SB_ENV_TEMP_MAX_C);
}

// LA RAZON DE USAR MEDIANA Y NO MEDIA. De la variable que sale de aqui comen
// el PID, el corte termico y la alarma de desviacion. Con la media, un sensor
// pegado a 25 C y consigna 36 llevaba la cabina real a 41.5 C sin que saltara
// ninguna de las tres, porque todas leen ese mismo numero. La mediana de tres
// siempre es una lectura real de un sensor.
void test_mediana_ignora_un_sensor_sesgado_bajo(void) {
  SbFusion f = fuse_temp(true, 36.0f, true, 36.2f, true, 25.0f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_EQUAL_UINT8(3, f.used);
  // 36.0 (la del medio), no 32.4 como daba la media.
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 36.0f, f.value);
}

void test_mediana_ignora_un_sensor_sesgado_alto(void) {
  SbFusion f = fuse_temp(true, 36.0f, true, 36.2f, true, 45.0f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 36.2f, f.value);
}

void test_tres_de_acuerdo_dan_la_del_medio(void) {
  SbFusion f = fuse_temp(true, 36.0f, true, 36.2f, true, 36.4f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_EQUAL_UINT8(3, f.used);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 36.2f, f.value);
}

// El orden en que llegan las posiciones no puede cambiar el resultado.
void test_la_mediana_no_depende_del_orden(void) {
  const float a = fuse_temp(true, 25.0f, true, 36.0f, true, 36.2f).value;
  const float b = fuse_temp(true, 36.2f, true, 25.0f, true, 36.0f).value;
  const float c = fuse_temp(true, 36.0f, true, 36.2f, true, 25.0f).value;
  TEST_ASSERT_FLOAT_WITHIN(0.01f, a, b);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, a, c);
}

// Con dos no hay tercero que arbitre: se promedian, y decidir cual descartar
// queda para el cribado que la motherboard hara mas adelante.
void test_dos_posiciones_se_promedian(void) {
  SbFusion f = fuse_temp(true, 36.0f, false, 0.0f, true, 36.4f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_EQUAL_UINT8(2, f.used);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 36.2f, f.value);
}

// Sin cribado: dos que discrepan siguen dando medida. Es una decision
// consciente -- el cribado futuro es quien debera detectarlo.
void test_dos_en_desacuerdo_siguen_dando_medida(void) {
  SbFusion f = fuse_temp(true, 36.0f, false, 0.0f, true, 25.0f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_EQUAL_UINT8(2, f.used);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 30.5f, f.value);
}

void test_una_sola_posicion_vale(void) {
  SbFusion f = fuse_temp(false, 0.0f, true, 36.5f, false, 0.0f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_EQUAL_UINT8(1, f.used);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 36.5f, f.value);
}

// Sin ninguna lectura no hay medida: el llamante no refresca el sello y salta
// ALARM_AIR_SENSOR_FAULT, igual que con un STS35 averiado.
void test_sin_posiciones_validas_no_hay_medida(void) {
  SbFusion f = fuse_temp(false, 0.0f, false, 0.0f, false, 0.0f);
  TEST_ASSERT_FALSE(f.valid);
  TEST_ASSERT_EQUAL_UINT8(0, f.used);
}

// Descartar un valor imposible no es cribado: es lo que ya hacia el camino
// I2C. Una incubadora a 8 C no esta midiendo su cabina.
void test_valores_imposibles_no_cuentan(void) {
  SbFusion f = fuse_temp(true, 8.0f, true, 36.0f, true, 36.2f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_EQUAL_UINT8(2, f.used);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 36.1f, f.value);

  SbFusion g = fuse_temp(true, 8.0f, true, 9.0f, true, 70.0f);
  TEST_ASSERT_FALSE(g.valid);
}

void test_humedad_usa_su_propio_rango(void) {
  const bool valid[3] = {true, true, true};
  const float value[3] = {45.0f, 47.0f, 80.0f};
  SbFusion f = sb_fuse(valid, value, 0.0f, 100.0f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 47.0f, f.value);  // mediana
}

// ---------------------------------------------------------- V19: dos sensores

static SbAirFusion fuse_pair(bool v0, float t0, bool v1, float t1,
                             bool v2 = false, float t2 = 0.0f) {
  const bool valid[3] = {v0, v1, v2};
  const float value[3] = {t0, t1, t2};
  return sb_fuse_air_pair(valid, value);
}

void test_v19_de_acuerdo_controla_la_media(void) {
  SbAirFusion f = fuse_pair(true, 36.0f, true, 36.4f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_EQUAL_UINT8(2, f.used);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 36.2f, f.value);
}

// EL FALLO QUE MOTIVA ESTO: uno pegado a 25 C y el otro midiendo la cabina de
// verdad a 40,5 C. La media (32,75) no llega ni a la consigna ni al corte.
void test_v19_un_sensor_pegado_en_frio_no_tapa_el_calor(void) {
  SbAirFusion f = fuse_pair(true, 25.0f, true, 40.5f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.5f, f.value);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.5f, f.cutout);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 15.5f, f.spread);
}

void test_v19_no_importa_que_posicion_falle(void) {
  SbAirFusion f = fuse_pair(true, 40.5f, true, 25.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.5f, f.value);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.5f, f.cutout);
}

// Aun de acuerdo, el corte no se fia de la media: 39,8 y 40,2 dan 40,0.
void test_v19_el_corte_mira_siempre_la_mas_caliente(void) {
  SbAirFusion f = fuse_pair(true, 39.8f, true, 40.2f);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.0f, f.value);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 40.2f, f.cutout);
}

void test_v19_en_el_limite_de_diferencia_sigue_la_media(void) {
  SbAirFusion f = fuse_pair(true, 36.0f, true, 37.0f);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 36.5f, f.value);
}

// Entre los dos limites pasa de la media a la mas caliente poco a poco, y a
// partir del segundo manda la mas caliente.
void test_v19_entre_los_limites_se_acerca_a_la_mas_caliente(void) {
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 37.25f,
                           fuse_pair(true, 36.0f, true, 37.5f).value);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 38.0f,
                           fuse_pair(true, 36.0f, true, 38.0f).value);
}

// Visto en banco: los dos sensores en torno a 1,0 C de diferencia, y una
// decima movia el control 0,5 C de golpe. Una decima de entrada no puede mover
// el control mas de 0,15 C en ningun punto.
void test_v19_una_decima_no_hace_saltar_el_control(void) {
  float prev = fuse_pair(true, 24.0f, true, 24.0f).value;
  for (int d = 1; d <= 40; d++) {
    const float v = fuse_pair(true, 24.0f, true, 24.0f + 0.1f * d).value;
    TEST_ASSERT_TRUE(v >= prev);
    TEST_ASSERT_TRUE(v - prev <= 0.151f);
    prev = v;
  }
}

// Sala a 10 C: hay medida, y por tanto se puede calentar.
void test_v19_arranca_en_una_sala_a_diez_grados(void) {
  SbAirFusion f = fuse_pair(true, 10.0f, true, 9.6f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_EQUAL_UINT8(2, f.used);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 9.8f, f.value);
}

void test_v19_por_debajo_del_suelo_no_es_medida(void) {
  TEST_ASSERT_FALSE(fuse_pair(true, 4.0f, true, -45.0f).valid);
}

// Las demas placas no cambian: su suelo sigue en 15 C.
void test_las_demas_placas_conservan_su_suelo(void) {
  TEST_ASSERT_FALSE(fuse_temp(true, 10.0f, true, 10.0f, false, 0.0f).valid);
}

void test_v19_con_un_solo_sensor_usa_ese(void) {
  SbAirFusion f = fuse_pair(false, 0.0f, true, 36.5f);
  TEST_ASSERT_TRUE(f.valid);
  TEST_ASSERT_EQUAL_UINT8(1, f.used);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 36.5f, f.value);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 36.5f, f.cutout);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.0f, f.spread);
}

// Con tres hay mediana, que ya aguanta uno malo en cualquier sentido: ni el
// control ni el corte se van con el que lee de mas.
void test_v19_con_tres_sigue_la_mediana(void) {
  SbAirFusion f = fuse_pair(true, 36.0f, true, 36.2f, true, 45.0f);
  TEST_ASSERT_EQUAL_UINT8(3, f.used);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 36.2f, f.value);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 36.2f, f.cutout);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_v19_de_acuerdo_controla_la_media);
  RUN_TEST(test_v19_un_sensor_pegado_en_frio_no_tapa_el_calor);
  RUN_TEST(test_v19_no_importa_que_posicion_falle);
  RUN_TEST(test_v19_el_corte_mira_siempre_la_mas_caliente);
  RUN_TEST(test_v19_en_el_limite_de_diferencia_sigue_la_media);
  RUN_TEST(test_v19_entre_los_limites_se_acerca_a_la_mas_caliente);
  RUN_TEST(test_v19_una_decima_no_hace_saltar_el_control);
  RUN_TEST(test_v19_arranca_en_una_sala_a_diez_grados);
  RUN_TEST(test_v19_por_debajo_del_suelo_no_es_medida);
  RUN_TEST(test_las_demas_placas_conservan_su_suelo);
  RUN_TEST(test_v19_con_un_solo_sensor_usa_ese);
  RUN_TEST(test_v19_con_tres_sigue_la_mediana);
  RUN_TEST(test_mediana_ignora_un_sensor_sesgado_bajo);
  RUN_TEST(test_mediana_ignora_un_sensor_sesgado_alto);
  RUN_TEST(test_tres_de_acuerdo_dan_la_del_medio);
  RUN_TEST(test_la_mediana_no_depende_del_orden);
  RUN_TEST(test_dos_posiciones_se_promedian);
  RUN_TEST(test_dos_en_desacuerdo_siguen_dando_medida);
  RUN_TEST(test_una_sola_posicion_vale);
  RUN_TEST(test_sin_posiciones_validas_no_hay_medida);
  RUN_TEST(test_valores_imposibles_no_cuentan);
  RUN_TEST(test_humedad_usa_su_propio_rango);
  return UNITY_END();
}
