#include <math.h>
#include <string.h>

#include <unity.h>

#include "modules/util/json_reader.h"
#include "modules/util/ppg_snapshot_plan.h"

#define INTERVAL (5UL * 60UL * 1000UL)
#define RETRY 10000UL

static PpgAutoCapture st;

void setUp(void) { st = PpgAutoCapture{}; }
void tearDown(void) {}

// --- Troceado -------------------------------------------------------------

void test_chunk_end_takes_a_full_chunk(void) {
  TEST_ASSERT_EQUAL_UINT16(25, ppg_chunk_end(0, 400, 25));
  TEST_ASSERT_EQUAL_UINT16(400, ppg_chunk_end(375, 400, 25));
}

void test_chunk_end_clamps_the_last_partial_chunk(void) {
  TEST_ASSERT_EQUAL_UINT16(10, ppg_chunk_end(0, 10, 25));
  TEST_ASSERT_EQUAL_UINT16(401, ppg_chunk_end(400, 401, 25));
}

void test_chunks_cover_every_sample_exactly_once(void) {
  uint16_t next = 0, chunks = 0;
  while (next < 400) {
    uint16_t end = ppg_chunk_end(next, 400, PPG_SNAPSHOT_CHUNK_SAMPLES);
    TEST_ASSERT_TRUE(end > next);
    next = end;
    chunks++;
  }
  TEST_ASSERT_EQUAL_UINT16(400, next);
  TEST_ASSERT_EQUAL_UINT16((400 + PPG_SNAPSHOT_CHUNK_SAMPLES - 1) /
                               PPG_SNAPSHOT_CHUNK_SAMPLES,
                           chunks);
}

void test_chunk_end_never_passes_n_even_near_uint16_max(void) {
  TEST_ASSERT_EQUAL_UINT16(65535, ppg_chunk_end(65530, 65535, 25));
}

// --- Timestamps -----------------------------------------------------------

void test_last_sample_is_now_and_first_goes_back(void) {
  const uint64_t last = 1790199209000ULL;
  TEST_ASSERT_TRUE(ppg_sample_ts_ms(last, 400, 399, 20) == last);
  TEST_ASSERT_TRUE(ppg_sample_ts_ms(last, 400, 0, 20) == last - 399ULL * 20ULL);
}

void test_timestamps_are_contiguous_across_a_chunk_boundary(void) {
  // Los trozos se mandan en momentos distintos, pero el ts sale de la muestra,
  // no del reloj al mandar: la onda queda continua en TB.
  const uint64_t last = 1790199209000ULL;
  TEST_ASSERT_TRUE(ppg_sample_ts_ms(last, 400, 25, 20) -
                       ppg_sample_ts_ms(last, 400, 24, 20) ==
                   20ULL);
}

// --- JSON de un trozo -----------------------------------------------------

void test_worst_case_chunk_fits_the_mqtt_budget(void) {
  // Si un trozo no cabe en el buffer del cliente MQTT, la librería lo manda en
  // streaming de 64 B en 64 B (ThingsBoard.h, Serialize_Json) y vuelve el
  // atasco que motivó trocear. Peor caso: ts de 13 cifras y el float de
  // texto más largo, 16 caracteres: signo, nueve decimales y exponente de
  // dos cifras ("-1.175494351e-38"). ppg_disp sale más corto (~1e-5).
  float samples[PPG_SNAPSHOT_CHUNK_SAMPLES];
  for (int i = 0; i < PPG_SNAPSHOT_CHUNK_SAMPLES; i++)
    samples[i] = -1.1754944e-38f;
  char json[PPG_SNAPSHOT_CHUNK_JSON_BUDGET + 1];
  uint16_t end = 0;
  size_t const len = ppg_chunk_to_json(json, sizeof(json), samples, 0, 400,
                                       9999999999999ULL, 20, &end);
  TEST_ASSERT_EQUAL_UINT16(PPG_SNAPSHOT_CHUNK_SAMPLES, end);
  TEST_ASSERT_TRUE(len > 0);
  TEST_ASSERT_LESS_OR_EQUAL(PPG_SNAPSHOT_CHUNK_JSON_BUDGET, len);
  TEST_ASSERT_EQUAL_UINT(strlen(json), len);
  // 66 characters a point, a comma between two and the two brackets: the
  // very length the chunk had when the ArduinoJson library wrote it.
  TEST_ASSERT_EQUAL_UINT(2 + PPG_SNAPSHOT_CHUNK_SAMPLES * 67 - 1, len);
  TEST_ASSERT_NOT_NULL(strstr(json, ":-1.175494351e-38}"));
}

void test_chunk_json_has_ts_and_value_per_sample(void) {
  float samples[400];
  for (int i = 0; i < 400; i++)
    samples[i] = (float)i;
  char json[1024];
  const uint64_t last = 1790199209000ULL;
  uint16_t end = 0;
  TEST_ASSERT_TRUE(ppg_chunk_to_json(json, sizeof(json), samples, 388, 400,
                                     last, 20, &end) > 0);
  TEST_ASSERT_EQUAL_UINT16(400, end);
  // Read back with the unit's own reader, which takes only strict JSON.
  JsonValue series;
  TEST_ASSERT_TRUE(jsonParse(json, &series));
  TEST_ASSERT_TRUE(series.is(JsonKind::Array));
  int count = 0;
  for (JsonValue p = jsonFirst(series); p.exists(); p = jsonNext(series, p)) {
    double ts = 0.0;
    double value = NAN;
    TEST_ASSERT_TRUE(jsonNumber(jsonMember(p, "ts"), &ts));
    TEST_ASSERT_TRUE(jsonNumber(
        jsonMember(jsonMember(p, "values"), "PPG_snapshot_v1"), &value));
    // A time in ms since 1970 is exact in a double (it is below 2^53).
    TEST_ASSERT_TRUE(ts == (double)(last - (uint64_t)(11 - count) * 20ULL));
    TEST_ASSERT_EQUAL_FLOAT((float)(388 + count), (float)value);
    count++;
  }
  TEST_ASSERT_EQUAL(12, count);
}

void test_chunk_json_is_the_text_the_library_wrote(void) {
  // This text was written by ArduinoJson 6.21.5 for these five samples, the
  // last time it was part of IncuNest-DC. ThingsBoard has to go on receiving
  // it character by character: no spaces, "ts" first, up to nine decimals
  // with the zeros at the end removed, and null for what is not a number.
  const float samples[5] = {0.0f, -1.2345679e-05f, 0.25f, 12345.678f, NAN};
  char json[512];
  uint16_t end = 0;
  size_t const len = ppg_chunk_to_json(json, sizeof(json), samples, 0, 5,
                                       1790199201020ULL, 20, &end);
  const char *const expected =
      "[{\"ts\":1790199200940,\"values\":{\"PPG_snapshot_v1\":0}},"
      "{\"ts\":1790199200960,\"values\":{\"PPG_snapshot_v1\":-0.000012346}},"
      "{\"ts\":1790199200980,\"values\":{\"PPG_snapshot_v1\":0.25}},"
      "{\"ts\":1790199201000,\"values\":{\"PPG_snapshot_v1\":12345.67773}},"
      "{\"ts\":1790199201020,\"values\":{\"PPG_snapshot_v1\":null}}]";
  TEST_ASSERT_EQUAL_STRING(expected, json);
  TEST_ASSERT_EQUAL_UINT(strlen(expected), len);
  TEST_ASSERT_EQUAL_UINT16(5, end);
}

void test_chunk_json_that_does_not_fit_is_refused_whole(void) {
  const float samples[3] = {1.0f, 2.0f, 3.0f};
  char json[256];
  uint16_t end = 0;
  size_t const len = ppg_chunk_to_json(json, sizeof(json), samples, 0, 3,
                                       1790199201020ULL, 20, &end);
  TEST_ASSERT_TRUE(len > 0);
  // One byte short of the text and its end: nothing, never a cut text.
  char tight[256];
  memset(tight, 'x', sizeof(tight));
  end = 0;
  TEST_ASSERT_EQUAL_UINT(0, ppg_chunk_to_json(tight, len, samples, 0, 3,
                                              1790199201020ULL, 20, &end));
  TEST_ASSERT_EQUAL_STRING("", tight);
  TEST_ASSERT_EQUAL_UINT16(3, end);  // where the chunk ends is said all the same
  TEST_ASSERT_EQUAL_UINT(len, ppg_chunk_to_json(tight, len + 1, samples, 0, 3,
                                                1790199201020ULL, 20, &end));
  TEST_ASSERT_EQUAL_STRING(json, tight);
  TEST_ASSERT_EQUAL_UINT(0, ppg_chunk_to_json(nullptr, 64, samples, 0, 3,
                                              1790199201020ULL, 20, &end));
  // No sample left: an empty array, as before.
  TEST_ASSERT_EQUAL_UINT(2, ppg_chunk_to_json(json, sizeof(json), samples, 3,
                                              3, 1790199201020ULL, 20, &end));
  TEST_ASSERT_EQUAL_STRING("[]", json);
}

// --- Tiempo con vuelta de millis() ----------------------------------------

void test_elapsed_basic(void) {
  TEST_ASSERT_FALSE(ppg_elapsed(1000, 900, 250));
  TEST_ASSERT_TRUE(ppg_elapsed(1150, 900, 250));
}

void test_elapsed_survives_millis_wraparound(void) {
  TEST_ASSERT_TRUE(ppg_elapsed(100, 0xFFFFFF00u, 250));
  TEST_ASSERT_FALSE(ppg_elapsed(10, 0xFFFFFF00u, 1000));
}

// --- Captura automática ---------------------------------------------------

void test_first_attempt_is_immediate_after_boot(void) {
  TEST_ASSERT_TRUE(ppg_autocapture_due(&st, 0, INTERVAL, RETRY));
  TEST_ASSERT_TRUE(ppg_autocapture_due(&st, 3000, INTERVAL, RETRY));
}

void test_after_a_capture_waits_the_full_interval(void) {
  ppg_autocapture_record(&st, 1000, true);
  TEST_ASSERT_FALSE(ppg_autocapture_due(&st, 1000 + RETRY, INTERVAL, RETRY));
  TEST_ASSERT_FALSE(ppg_autocapture_due(&st, 1000 + INTERVAL - 1, INTERVAL, RETRY));
  TEST_ASSERT_TRUE(ppg_autocapture_due(&st, 1000 + INTERVAL, INTERVAL, RETRY));
}

void test_without_signal_retries_soon_not_a_full_interval(void) {
  ppg_autocapture_record(&st, 1000, false);
  TEST_ASSERT_FALSE(ppg_autocapture_due(&st, 1000 + RETRY - 1, INTERVAL, RETRY));
  TEST_ASSERT_TRUE(ppg_autocapture_due(&st, 1000 + RETRY, INTERVAL, RETRY));
}

void test_failed_retries_do_not_shorten_the_interval_after_a_capture(void) {
  // Captura a t=1000; si luego se quita el dedo, los reintentos sin señal no
  // deben adelantar la siguiente captura: sigue tocando a 1000 + INTERVAL.
  ppg_autocapture_record(&st, 1000, true);
  const uint32_t t = 1000 + INTERVAL;
  TEST_ASSERT_TRUE(ppg_autocapture_due(&st, t, INTERVAL, RETRY));
  ppg_autocapture_record(&st, t, false);
  TEST_ASSERT_FALSE(ppg_autocapture_due(&st, t + RETRY - 1, INTERVAL, RETRY));
  TEST_ASSERT_TRUE(ppg_autocapture_due(&st, t + RETRY, INTERVAL, RETRY));
}

void test_autocapture_survives_millis_wraparound(void) {
  ppg_autocapture_record(&st, 0xFFFFF000u, true);
  TEST_ASSERT_FALSE(ppg_autocapture_due(&st, 0x00000100u, INTERVAL, RETRY));
  TEST_ASSERT_TRUE(
      ppg_autocapture_due(&st, 0xFFFFF000u + INTERVAL, INTERVAL, RETRY));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_chunk_end_takes_a_full_chunk);
  RUN_TEST(test_chunk_end_clamps_the_last_partial_chunk);
  RUN_TEST(test_chunks_cover_every_sample_exactly_once);
  RUN_TEST(test_chunk_end_never_passes_n_even_near_uint16_max);
  RUN_TEST(test_last_sample_is_now_and_first_goes_back);
  RUN_TEST(test_timestamps_are_contiguous_across_a_chunk_boundary);
  RUN_TEST(test_worst_case_chunk_fits_the_mqtt_budget);
  RUN_TEST(test_chunk_json_has_ts_and_value_per_sample);
  RUN_TEST(test_chunk_json_is_the_text_the_library_wrote);
  RUN_TEST(test_chunk_json_that_does_not_fit_is_refused_whole);
  RUN_TEST(test_elapsed_basic);
  RUN_TEST(test_elapsed_survives_millis_wraparound);
  RUN_TEST(test_first_attempt_is_immediate_after_boot);
  RUN_TEST(test_after_a_capture_waits_the_full_interval);
  RUN_TEST(test_without_signal_retries_soon_not_a_full_interval);
  RUN_TEST(test_failed_retries_do_not_shorten_the_interval_after_a_capture);
  RUN_TEST(test_autocapture_survives_millis_wraparound);
  return UNITY_END();
}
