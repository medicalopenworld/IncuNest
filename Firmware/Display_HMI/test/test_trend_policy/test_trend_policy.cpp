#include <unity.h>

#include "modules/trend/trend_policy.h"

void setUp(void) {}
void tearDown(void) {}

// ActuationMode: 0 apagado, 1 temperatura, 2 humedad, 3 ambas.

void test_off_validates_no_setpoint(void) {
  for (int mode = 0; mode < 2; mode++) {
    const TrendSetpointValidity v = trend_setpoint_validity(0, mode != 0);
    TEST_ASSERT_FALSE(v.air);
    TEST_ASSERT_FALSE(v.skin);
    TEST_ASSERT_FALSE(v.hum);
  }
}

void test_temperature_in_air_mode_validates_only_air(void) {
  const TrendSetpointValidity v = trend_setpoint_validity(1, true);
  TEST_ASSERT_TRUE(v.air);
  TEST_ASSERT_FALSE(v.skin);
  TEST_ASSERT_FALSE(v.hum);
}

void test_temperature_in_skin_mode_validates_only_skin(void) {
  const TrendSetpointValidity v = trend_setpoint_validity(1, false);
  TEST_ASSERT_FALSE(v.air);
  TEST_ASSERT_TRUE(v.skin);
  TEST_ASSERT_FALSE(v.hum);
}

void test_humidity_only_validates_only_humidity_whatever_the_mode(void) {
  for (int mode = 0; mode < 2; mode++) {
    const TrendSetpointValidity v = trend_setpoint_validity(2, mode != 0);
    TEST_ASSERT_FALSE(v.air);
    TEST_ASSERT_FALSE(v.skin);
    TEST_ASSERT_TRUE(v.hum);
  }
}

void test_temperature_and_humidity_in_skin_mode(void) {
  const TrendSetpointValidity v = trend_setpoint_validity(3, false);
  TEST_ASSERT_FALSE(v.air);
  TEST_ASSERT_TRUE(v.skin);
  TEST_ASSERT_TRUE(v.hum);
}

void test_temperature_and_humidity_in_air_mode(void) {
  const TrendSetpointValidity v = trend_setpoint_validity(3, true);
  TEST_ASSERT_TRUE(v.air);
  TEST_ASSERT_FALSE(v.skin);
  TEST_ASSERT_TRUE(v.hum);
}

// Un valor que la placa no sabe producir (linea corrupta, version futura) no
// puede encender una linea de consigna.
void test_out_of_range_actuation_validates_nothing(void) {
  const int bad[] = {-1, 4, 99, 0x7FFFFFFF};
  for (int a : bad) {
    const TrendSetpointValidity v = trend_setpoint_validity(a, true);
    TEST_ASSERT_FALSE(v.air);
    TEST_ASSERT_FALSE(v.skin);
    TEST_ASSERT_FALSE(v.hum);
  }
}

void test_slot_to_px_maps_window_edges(void) {
  // 1440 ranuras sobre 672 px.
  TEST_ASSERT_EQUAL_INT(0, trend_slot_to_px(1000, 1000, 1440, 672));
  TEST_ASSERT_EQUAL_INT(336, trend_slot_to_px(1720, 1000, 1440, 672));
  TEST_ASSERT_EQUAL_INT(671, trend_slot_to_px(2439, 1000, 1440, 672));
}

void test_slot_to_px_rejects_outside_the_window(void) {
  TEST_ASSERT_EQUAL_INT(-1, trend_slot_to_px(999, 1000, 1440, 672));
  TEST_ASSERT_EQUAL_INT(-1, trend_slot_to_px(2440, 1000, 1440, 672));
  TEST_ASSERT_EQUAL_INT(-1, trend_slot_to_px(0, 1000, 1440, 672));
}

void test_slot_to_px_rejects_invalid_geometry(void) {
  TEST_ASSERT_EQUAL_INT(-1, trend_slot_to_px(5, 0, 0, 672));
  TEST_ASSERT_EQUAL_INT(-1, trend_slot_to_px(5, 0, 100, 0));
  TEST_ASSERT_EQUAL_INT(-1, trend_slot_to_px(5, 0, -3, 672));
}

void test_slot_to_px_works_with_epoch_sized_slots(void) {
  const int64_t start = 177000000;  // ~ ranuras de epoch/10 de 2026
  TEST_ASSERT_EQUAL_INT(0, trend_slot_to_px(start, start, 8640, 672));
  TEST_ASSERT_EQUAL_INT(671, trend_slot_to_px(start + 8639, start, 8640, 672));
}

void test_mark_kind_follows_priority_when_raised(void) {
  TEST_ASSERT_EQUAL_INT(TREND_MARK_LOW, trend_mark_kind(0, true));
  TEST_ASSERT_EQUAL_INT(TREND_MARK_MEDIUM, trend_mark_kind(1, true));
  TEST_ASSERT_EQUAL_INT(TREND_MARK_HIGH, trend_mark_kind(2, true));
}

void test_mark_kind_cleared_ignores_priority(void) {
  for (uint8_t p = 0; p < 3; p++)
    TEST_ASSERT_EQUAL_INT(TREND_MARK_CLEARED, trend_mark_kind(p, false));
}

// Prioridad desconocida: la marca mas severa, nunca una que parezca leve.
void test_mark_kind_unknown_priority_is_treated_as_high(void) {
  TEST_ASSERT_EQUAL_INT(TREND_MARK_HIGH, trend_mark_kind(3, true));
  TEST_ASSERT_EQUAL_INT(TREND_MARK_HIGH, trend_mark_kind(255, true));
}

// ---- Politica de volcado ----

namespace {
constexpr int64_t SLOT_A = 170000100;
}

void test_dump_constants_are_30_min_and_20_min(void) {
  TEST_ASSERT_EQUAL_UINT32(1800000u, TREND_DUMP_PERIOD_MS);
  TEST_ASSERT_EQUAL_UINT32(1200000u, TREND_DUMP_LOCK_MIN_MS);
  TEST_ASSERT_EQUAL_UINT32(4096u, (uint32_t)TREND_CHUNK_BYTES);
  TEST_ASSERT_EQUAL_UINT32(50u, TREND_CHUNK_GAP_MS);
}

void test_dump_never_without_synced_clock_or_samples(void) {
  TrendDumpState d;
  trend_dump_init(&d, 1000);
  const uint32_t later = 1000 + TREND_DUMP_PERIOD_MS + 5;
  TEST_ASSERT_FALSE(trend_dump_due(&d, false, true, SLOT_A, later, false));
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, false, 0, later, false));
  TEST_ASSERT_TRUE(trend_dump_due(&d, true, true, SLOT_A, later, false));
}

void test_dump_waits_a_full_period_from_start(void) {
  TrendDumpState d;
  trend_dump_init(&d, 50000);
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A, 50000, false));
  TEST_ASSERT_FALSE(
      trend_dump_due(&d, true, true, SLOT_A, 50000 + TREND_DUMP_PERIOD_MS - 1, false));
  TEST_ASSERT_TRUE(
      trend_dump_due(&d, true, true, SLOT_A, 50000 + TREND_DUMP_PERIOD_MS, false));
}

void test_lock_entry_dumps_only_after_the_minimum_gap(void) {
  TrendDumpState d;
  trend_dump_init(&d, 0);
  TEST_ASSERT_FALSE(
      trend_dump_due(&d, true, true, SLOT_A, TREND_DUMP_LOCK_MIN_MS - 1, true));
  TEST_ASSERT_TRUE(trend_dump_due(&d, true, true, SLOT_A, TREND_DUMP_LOCK_MIN_MS, true));
  // Sin entrada en bloqueo, esa misma hora todavia no toca.
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A, TREND_DUMP_LOCK_MIN_MS, false));
}

void test_nothing_new_since_the_last_dump_means_no_dump(void) {
  TrendDumpState d;
  trend_dump_init(&d, 0);
  trend_dump_done(&d, 10000, SLOT_A);
  const uint32_t later = 10000 + TREND_DUMP_PERIOD_MS + 1;
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A, later, false));
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A, later, true));
  TEST_ASSERT_TRUE(trend_dump_due(&d, true, true, SLOT_A + 1, later, false));
}

void test_done_restarts_the_period(void) {
  TrendDumpState d;
  trend_dump_init(&d, 0);
  trend_dump_done(&d, 400000, SLOT_A);
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A + 10,
                                   400000 + TREND_DUMP_PERIOD_MS - 1, false));
  TEST_ASSERT_TRUE(trend_dump_due(&d, true, true, SLOT_A + 10,
                                  400000 + TREND_DUMP_PERIOD_MS, false));
}

// Un fallo no se reintenta en bucle ni da la ranura por guardada.
void test_failed_waits_a_full_period_and_keeps_the_slot_unsaved(void) {
  TrendDumpState d;
  trend_dump_init(&d, 0);
  trend_dump_failed(&d, 400000);
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A, 400000 + 1000, false));
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A,
                                   400000 + TREND_DUMP_LOCK_MIN_MS, false));
  TEST_ASSERT_TRUE(trend_dump_due(&d, true, true, SLOT_A,
                                  400000 + TREND_DUMP_PERIOD_MS, false));
  TEST_ASSERT_FALSE(d.haveDumped);
}

// millis() da la vuelta a los 49 dias: la resta sin signo lo absorbe.
// Un atraso se guarda por trozos, uno por minuto; al acabar, vuelve el periodo.
void test_backlog_chunks_are_one_minute_apart(void) {
  TrendDumpState d;
  trend_dump_init(&d, 0);
  trend_dump_partial(&d, 400000, SLOT_A);
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A + 500,
                                   400000 + TREND_CATCHUP_GAP_MS - 1, false));
  TEST_ASSERT_TRUE(trend_dump_due(&d, true, true, SLOT_A + 500,
                                  400000 + TREND_CATCHUP_GAP_MS, false));
  trend_dump_done(&d, 500000, SLOT_A + 500);
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A + 510,
                                   500000 + TREND_CATCHUP_GAP_MS, false));
  // Un fallo a mitad espera el periodo entero: nunca en bucle.
  trend_dump_partial(&d, 600000, SLOT_A + 600);
  trend_dump_failed(&d, 700000);
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A + 900,
                                   700000 + TREND_CATCHUP_GAP_MS, false));
}

void test_dump_timing_survives_the_millis_wraparound(void) {
  TrendDumpState d;
  const uint32_t start = 0xFFFFFF00u;
  trend_dump_init(&d, start);
  const uint32_t before = start + TREND_DUMP_PERIOD_MS - 1;   // ya envuelto
  const uint32_t at = start + TREND_DUMP_PERIOD_MS;
  TEST_ASSERT_TRUE(before < start);
  TEST_ASSERT_FALSE(trend_dump_due(&d, true, true, SLOT_A, before, false));
  TEST_ASSERT_TRUE(trend_dump_due(&d, true, true, SLOT_A, at, false));
}

void test_chunks_are_paced_at_least_50_ms_apart(void) {
  TEST_ASSERT_FALSE(trend_chunk_due(1049, 1000));
  TEST_ASSERT_TRUE(trend_chunk_due(1050, 1000));
  TEST_ASSERT_TRUE(trend_chunk_due(5000, 1000));
  // Con la vuelta de millis().
  TEST_ASSERT_FALSE(trend_chunk_due(20, 0xFFFFFFF0u));
  TEST_ASSERT_TRUE(trend_chunk_due(50, 0xFFFFFFF0u));
}

// ---- E/S solo sin alarma y con el enlace vivo (C2) ----

void test_io_is_allowed_only_without_alarm_and_with_a_live_link(void) {
  TEST_ASSERT_TRUE(trend_io_allowed(false, false));
  TEST_ASSERT_FALSE(trend_io_allowed(true, false));   // cualquier alarma
  TEST_ASSERT_FALSE(trend_io_allowed(false, true));   // enlace caido
  TEST_ASSERT_FALSE(trend_io_allowed(true, true));
}

// ---- Fichero rechazado por el reloj (A3) ----

void test_a_rejected_file_blocks_the_dump_until_the_grace_expires(void) {
  TEST_ASSERT_EQUAL_UINT32(1800000u, TREND_REJECT_GRACE_MS);
  TEST_ASSERT_TRUE(trend_dump_blocked_by_rejected_file(true, 1000, 1000));
  TEST_ASSERT_TRUE(trend_dump_blocked_by_rejected_file(
      true, 1000, 1000 + TREND_REJECT_GRACE_MS - 1));
  TEST_ASSERT_FALSE(trend_dump_blocked_by_rejected_file(
      true, 1000, 1000 + TREND_REJECT_GRACE_MS));
}

void test_without_a_rejected_file_nothing_is_blocked(void) {
  TEST_ASSERT_FALSE(trend_dump_blocked_by_rejected_file(false, 0, 5));
}

void test_the_grace_survives_the_millis_wraparound(void) {
  const uint32_t at = 0xFFFFFF00u;
  TEST_ASSERT_TRUE(trend_dump_blocked_by_rejected_file(true, at, at + 1000));
  TEST_ASSERT_FALSE(trend_dump_blocked_by_rejected_file(
      true, at, at + TREND_REJECT_GRACE_MS));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_io_is_allowed_only_without_alarm_and_with_a_live_link);
  RUN_TEST(test_a_rejected_file_blocks_the_dump_until_the_grace_expires);
  RUN_TEST(test_without_a_rejected_file_nothing_is_blocked);
  RUN_TEST(test_the_grace_survives_the_millis_wraparound);
  RUN_TEST(test_dump_constants_are_30_min_and_20_min);
  RUN_TEST(test_dump_never_without_synced_clock_or_samples);
  RUN_TEST(test_dump_waits_a_full_period_from_start);
  RUN_TEST(test_lock_entry_dumps_only_after_the_minimum_gap);
  RUN_TEST(test_nothing_new_since_the_last_dump_means_no_dump);
  RUN_TEST(test_done_restarts_the_period);
  RUN_TEST(test_failed_waits_a_full_period_and_keeps_the_slot_unsaved);
  RUN_TEST(test_backlog_chunks_are_one_minute_apart);
  RUN_TEST(test_dump_timing_survives_the_millis_wraparound);
  RUN_TEST(test_chunks_are_paced_at_least_50_ms_apart);
  RUN_TEST(test_off_validates_no_setpoint);
  RUN_TEST(test_temperature_in_air_mode_validates_only_air);
  RUN_TEST(test_temperature_in_skin_mode_validates_only_skin);
  RUN_TEST(test_humidity_only_validates_only_humidity_whatever_the_mode);
  RUN_TEST(test_temperature_and_humidity_in_skin_mode);
  RUN_TEST(test_temperature_and_humidity_in_air_mode);
  RUN_TEST(test_out_of_range_actuation_validates_nothing);
  RUN_TEST(test_slot_to_px_maps_window_edges);
  RUN_TEST(test_slot_to_px_rejects_outside_the_window);
  RUN_TEST(test_slot_to_px_rejects_invalid_geometry);
  RUN_TEST(test_slot_to_px_works_with_epoch_sized_slots);
  RUN_TEST(test_mark_kind_follows_priority_when_raised);
  RUN_TEST(test_mark_kind_cleared_ignores_priority);
  RUN_TEST(test_mark_kind_unknown_priority_is_treated_as_high);
  return UNITY_END();
}
