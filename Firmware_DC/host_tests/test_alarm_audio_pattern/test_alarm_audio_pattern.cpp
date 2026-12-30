#include <unity.h>
#include "alarm_audio_pattern.h"
#include "alarm_ids.h"

void setUp(void) {}
void tearDown(void) {}

// Tabla 3, MEDIA: 3 pulsos de 150 ms separados por y = 200 ms.
//   pulso 1 [0, 150)   pulso 2 [350, 500)   pulso 3 [700, 850)
// Es el patron que emiten LOS DOS transductores para ALARM_HMI_LINK_LOST: el
// de la placa y el del display. Si estos instantes cambian, cambian los dos.
void test_medium_burst_pulse_boundaries(void) {
  TEST_ASSERT_TRUE(alarm_audio_pulse_on(0, ALARM_PRIORITY_MEDIUM));
  TEST_ASSERT_TRUE(alarm_audio_pulse_on(149, ALARM_PRIORITY_MEDIUM));
  TEST_ASSERT_FALSE(alarm_audio_pulse_on(150, ALARM_PRIORITY_MEDIUM));

  TEST_ASSERT_FALSE(alarm_audio_pulse_on(349, ALARM_PRIORITY_MEDIUM));
  TEST_ASSERT_TRUE(alarm_audio_pulse_on(350, ALARM_PRIORITY_MEDIUM));
  TEST_ASSERT_TRUE(alarm_audio_pulse_on(499, ALARM_PRIORITY_MEDIUM));
  TEST_ASSERT_FALSE(alarm_audio_pulse_on(500, ALARM_PRIORITY_MEDIUM));

  TEST_ASSERT_FALSE(alarm_audio_pulse_on(699, ALARM_PRIORITY_MEDIUM));
  TEST_ASSERT_TRUE(alarm_audio_pulse_on(700, ALARM_PRIORITY_MEDIUM));
  TEST_ASSERT_TRUE(alarm_audio_pulse_on(849, ALARM_PRIORITY_MEDIUM));
  TEST_ASSERT_FALSE(alarm_audio_pulse_on(850, ALARM_PRIORITY_MEDIUM));
}

// La rafaga MEDIA dura 850 ms y el periodo es de 25 s: el resto es silencio.
// Ese 3,4 % de ciclo de trabajo es lo que ACOTA el enmascaramiento de una
// alarma ALTA de la placa cuando el display suena a la vez (design.md D2). Si
// alguien "afina" el patron y lo hace mas denso, se carga esa mitigacion: por
// eso el silencio se comprueba, y no solo los pulsos.
void test_medium_burst_is_silent_until_the_period_closes(void) {
  TEST_ASSERT_EQUAL_UINT32(850u, ALARM_BURST_LEN_MS_MEDIUM);
  for (uint32_t t = 850; t < 25000; t += 250) {
    TEST_ASSERT_FALSE(alarm_audio_pulse_on(t, ALARM_PRIORITY_MEDIUM));
  }
  TEST_ASSERT_FALSE(alarm_audio_pulse_on(24999, ALARM_PRIORITY_MEDIUM));
}

// Table 3, HIGH: ten pulses with the gaps x, x, 2x + td, x, a pause, x, x,
// 2x + td, x (finding PRB-90). With x = 100 ms and td = 150 ms: 100 and 350 ms
// inside each half and 700 ms between the two.
void test_high_burst_follows_the_rhythm_of_table_3(void) {
  TEST_ASSERT_EQUAL_UINT32(350u, ALARM_TRIPLET_GAP_MS);
  TEST_ASSERT_EQUAL_UINT32(700u, ALARM_GROUP_GAP_MS);
  static const uint32_t starts[10] = {0,    250,  500,  1000, 1250,
                                      2100, 2350, 2600, 3100, 3350};
  for (uint32_t i = 0; i < 10; ++i) {
    if (i > 0) {
      TEST_ASSERT_FALSE(alarm_audio_pulse_on(starts[i] - 1, ALARM_PRIORITY_HIGH));
    }
    TEST_ASSERT_TRUE(alarm_audio_pulse_on(starts[i], ALARM_PRIORITY_HIGH));
    TEST_ASSERT_TRUE(alarm_audio_pulse_on(starts[i] + 149, ALARM_PRIORITY_HIGH));
    TEST_ASSERT_FALSE(alarm_audio_pulse_on(starts[i] + 150, ALARM_PRIORITY_HIGH));
  }

  // Nothing else sounds: ten pulses of 150 ms in the whole period.
  uint32_t on = 0;
  for (uint32_t t = 0; t < 10000; ++t) {
    if (alarm_audio_pulse_on(t, ALARM_PRIORITY_HIGH)) {
      ++on;
    }
  }
  TEST_ASSERT_EQUAL_UINT32(10u * ALARM_PULSE_MS, on);

  // The nine gaps, one by one.
  static const uint32_t gaps[9] = {100, 100, 350, 100, 700, 100, 100, 350, 100};
  for (uint32_t i = 0; i < 9; ++i) {
    TEST_ASSERT_EQUAL_UINT32(gaps[i], alarm_audio_gap_after_ms(i, ALARM_PRIORITY_HIGH));
  }
  TEST_ASSERT_EQUAL_UINT32(200u, alarm_audio_gap_after_ms(0, ALARM_PRIORITY_MEDIUM));
  TEST_ASSERT_EQUAL_UINT32(200u, alarm_audio_gap_after_ms(1, ALARM_PRIORITY_MEDIUM));

  // Half a burst ends with the fifth pulse; the whole one lasts 3500 ms.
  TEST_ASSERT_EQUAL_UINT32(1400u, ALARM_HALF_BURST_MS_HIGH);
  TEST_ASSERT_EQUAL_UINT32(3500u, ALARM_BURST_LEN_MS_HIGH);
  TEST_ASSERT_FALSE(alarm_audio_pulse_on(3500, ALARM_PRIORITY_HIGH));
  TEST_ASSERT_FALSE(alarm_audio_pulse_on(5000, ALARM_PRIORITY_HIGH));
}

// BAJA: un solo pulso de 150 ms.
void test_low_burst_is_a_single_pulse(void) {
  TEST_ASSERT_TRUE(alarm_audio_pulse_on(0, ALARM_PRIORITY_LOW));
  TEST_ASSERT_TRUE(alarm_audio_pulse_on(149, ALARM_PRIORITY_LOW));
  TEST_ASSERT_FALSE(alarm_audio_pulse_on(150, ALARM_PRIORITY_LOW));
  TEST_ASSERT_FALSE(alarm_audio_pulse_on(20000, ALARM_PRIORITY_LOW));
}

// El periodo de cada prioridad es el de la Tabla 3, y el orden que la tabla
// pide se mantiene: el intervalo entre rafagas crece al bajar la prioridad.
void test_burst_periods_follow_table_3(void) {
  TEST_ASSERT_EQUAL_UINT32(10000u,
                           alarm_audio_burst_period_ms(ALARM_PRIORITY_HIGH));
  TEST_ASSERT_EQUAL_UINT32(25000u,
                           alarm_audio_burst_period_ms(ALARM_PRIORITY_MEDIUM));
  TEST_ASSERT_EQUAL_UINT32(30000u,
                           alarm_audio_burst_period_ms(ALARM_PRIORITY_LOW));

  const uint32_t gapHigh = 10000u - ALARM_BURST_LEN_MS_HIGH;
  const uint32_t gapMedium = 25000u - ALARM_BURST_LEN_MS_MEDIUM;
  const uint32_t gapLow = 30000u - ALARM_PULSE_MS;
  TEST_ASSERT_TRUE(gapMedium >= gapHigh);
  TEST_ASSERT_TRUE(gapLow >= gapMedium);
}

// Una prioridad que no se reconoce se trata como ALTA: sobreestimar la
// urgencia es la opcion seguridad-primero, igual que hace alarm_priority().
void test_unknown_priority_falls_back_to_high(void) {
  TEST_ASSERT_EQUAL_UINT32(10000u, alarm_audio_burst_period_ms(99));
  TEST_ASSERT_FALSE(alarm_audio_pulse_on(1550, 99));
  TEST_ASSERT_TRUE(alarm_audio_pulse_on(2100, 99));
}

// 6.10: el audio no cesa por haber sonado suficiente. La funcion es sin estado
// respecto al numero de rafagas emitidas, asi que el llamante que aplique el
// modulo del periodo obtiene el mismo patron a los 30 minutos que al principio.
void test_pattern_does_not_wear_out(void) {
  const uint32_t halfHour = 30u * 60u * 1000u;
  for (uint32_t burst = 0; burst * 25000u < halfHour; ++burst) {
    const uint32_t base = burst * 25000u;
    TEST_ASSERT_TRUE(
        alarm_audio_pulse_on(base % 25000u, ALARM_PRIORITY_MEDIUM));
    TEST_ASSERT_TRUE(
        alarm_audio_pulse_on((base + 700u) % 25000u, ALARM_PRIORITY_MEDIUM));
  }
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_medium_burst_pulse_boundaries);
  RUN_TEST(test_medium_burst_is_silent_until_the_period_closes);
  RUN_TEST(test_high_burst_follows_the_rhythm_of_table_3);
  RUN_TEST(test_low_burst_is_a_single_pulse);
  RUN_TEST(test_burst_periods_follow_table_3);
  RUN_TEST(test_unknown_priority_falls_back_to_high);
  RUN_TEST(test_pattern_does_not_wear_out);
  return UNITY_END();
}
