// Ring of 10 s slots of the 24 h trend of the display (stage D7,
// disp_trend_store and disp_trend_types of incunest_dc_display_logic): the
// cases of test_trend_store of the current display, without the ones of the
// restore from a file (prepend), which come with the persistence stage (D7b).
#include <unity.h>

#include <cmath>
#include <vector>

#include "disp_trend_store.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

// Small ring to be able to wrap around with few samples; the logic is the
// same as with 1440 or 8640 slots.
constexpr int CAP = 8;

struct Fixture {
  std::vector<int16_t> block;
  TrendStore store;
  explicit Fixture(int cap = CAP) : block(trend_store_bytes(cap) / 2, 0x5A5A) {
    trend_store_init(&store, block.data(), cap);
  }
};

TrendSample sample(int16_t air, int16_t skin, int16_t hum, int16_t spAir,
                   int16_t spSkin, int16_t spHum) {
  TrendSample s;
  s.v[TREND_AIR] = air;
  s.v[TREND_SKIN] = skin;
  s.v[TREND_HUM] = hum;
  s.v[TREND_SP_AIR] = spAir;
  s.v[TREND_SP_SKIN] = spSkin;
  s.v[TREND_SP_HUM] = spHum;
  return s;
}

// Sample recognisable by its slot, to check that each value is still in its
// place after wrapping around.
TrendSample tagged(int64_t slot) {
  const int16_t b = (int16_t)(slot & 0x3FFF);
  return sample(b, (int16_t)(b + 1), (int16_t)(b + 2), (int16_t)(b + 3),
                (int16_t)(b + 4), (int16_t)(b + 5));
}

}  // namespace

void test_bytes_is_six_planar_series(void) {
  TEST_ASSERT_EQUAL_UINT32(6u * 8640u * 2u, (uint32_t)trend_store_bytes(8640));
  TEST_ASSERT_EQUAL_UINT32(6u * 8u * 2u, (uint32_t)trend_store_bytes(8));
}

void test_empty_store_reads_nothing(void) {
  Fixture f;
  TrendSample out;
  TEST_ASSERT_EQUAL_INT(0, f.store.count);
  TEST_ASSERT_FALSE(trend_store_get(&f.store, 0, &out));
  TEST_ASSERT_FALSE(trend_store_get(&f.store, 100, &out));
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_store_value(&f.store, TREND_AIR, 5));
  TEST_ASSERT_EQUAL_INT64(0, trend_store_first_slot(&f.store));
}

void test_first_record_is_readable_in_all_series(void) {
  Fixture f;
  const TrendSample in = sample(367, 365, 550, 370, 366, 600);
  TEST_ASSERT_TRUE(trend_store_record(&f.store, 1000, &in));
  TEST_ASSERT_EQUAL_INT(1, f.store.count);
  TEST_ASSERT_EQUAL_INT64(1000, trend_store_first_slot(&f.store));
  TrendSample out;
  TEST_ASSERT_TRUE(trend_store_get(&f.store, 1000, &out));
  for (int s = 0; s < TREND_SERIES; s++) TEST_ASSERT_EQUAL_INT16(in.v[s], out.v[s]);
}

void test_consecutive_slots_do_not_fill_gaps(void) {
  Fixture f;
  for (int64_t s = 10; s < 14; s++) {
    const TrendSample in = tagged(s);
    TEST_ASSERT_TRUE(trend_store_record(&f.store, s, &in));
  }
  TEST_ASSERT_EQUAL_INT(4, f.store.count);
  for (int64_t s = 10; s < 14; s++) {
    TEST_ASSERT_EQUAL_INT16(tagged(s).v[TREND_HUM],
                            trend_store_value(&f.store, TREND_HUM, s));
  }
}

// A slot without telemetry takes its place on the X axis, in the SIX series
// (the setpoint too): without telemetry there is no known setpoint either.
void test_gap_is_filled_with_no_data_in_every_series(void) {
  Fixture f;
  const TrendSample a = tagged(100);
  const TrendSample b = tagged(105);
  TEST_ASSERT_TRUE(trend_store_record(&f.store, 100, &a));
  TEST_ASSERT_TRUE(trend_store_record(&f.store, 105, &b));
  TEST_ASSERT_EQUAL_INT(6, f.store.count);
  for (int64_t s = 101; s <= 104; s++) {
    for (int ser = 0; ser < TREND_SERIES; ser++)
      TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_store_value(&f.store, ser, s));
  }
  TEST_ASSERT_EQUAL_INT16(a.v[TREND_AIR], trend_store_value(&f.store, TREND_AIR, 100));
  TEST_ASSERT_EQUAL_INT16(b.v[TREND_SP_HUM],
                          trend_store_value(&f.store, TREND_SP_HUM, 105));
}

void test_repeated_or_older_slot_is_ignored(void) {
  Fixture f;
  const TrendSample a = tagged(50);
  const TrendSample other = sample(1, 2, 3, 4, 5, 6);
  TEST_ASSERT_TRUE(trend_store_record(&f.store, 50, &a));
  TEST_ASSERT_FALSE(trend_store_record(&f.store, 50, &other));
  TEST_ASSERT_FALSE(trend_store_record(&f.store, 49, &other));
  TEST_ASSERT_EQUAL_INT(1, f.store.count);
  TEST_ASSERT_EQUAL_INT64(50, f.store.lastSlot);
  TEST_ASSERT_EQUAL_INT16(a.v[TREND_AIR], trend_store_value(&f.store, TREND_AIR, 50));
}

void test_ring_wraps_keeping_only_the_most_recent(void) {
  Fixture f;
  for (int64_t s = 1; s <= 20; s++) {
    const TrendSample in = tagged(s);
    TEST_ASSERT_TRUE(trend_store_record(&f.store, s, &in));
  }
  TEST_ASSERT_EQUAL_INT(CAP, f.store.count);
  TEST_ASSERT_EQUAL_INT64(13, trend_store_first_slot(&f.store));
  TrendSample out;
  TEST_ASSERT_FALSE(trend_store_get(&f.store, 12, &out));
  TEST_ASSERT_FALSE(trend_store_get(&f.store, 21, &out));
  for (int64_t s = 13; s <= 20; s++) {
    TEST_ASSERT_TRUE(trend_store_get(&f.store, s, &out));
    for (int ser = 0; ser < TREND_SERIES; ser++)
      TEST_ASSERT_EQUAL_INT16(tagged(s).v[ser], out.v[ser]);
  }
}

// A gap larger than the ring: the only readable things are the new sample and
// the "no data" that precedes it, never old data relabelled.
void test_gap_larger_than_capacity_leaves_only_no_data_before_the_sample(void) {
  Fixture f;
  const TrendSample a = tagged(1);
  const TrendSample b = tagged(1000);
  TEST_ASSERT_TRUE(trend_store_record(&f.store, 1, &a));
  TEST_ASSERT_TRUE(trend_store_record(&f.store, 1000, &b));
  TEST_ASSERT_EQUAL_INT(CAP, f.store.count);
  TEST_ASSERT_EQUAL_INT16(b.v[TREND_AIR], trend_store_value(&f.store, TREND_AIR, 1000));
  for (int64_t s = 1000 - (CAP - 1); s < 1000; s++)
    TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_store_value(&f.store, TREND_AIR, s));
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_store_value(&f.store, TREND_AIR, 1));
}

void test_shift_relabels_without_moving_data(void) {
  Fixture f;
  for (int64_t s = 5; s <= 7; s++) {
    const TrendSample in = tagged(s);
    trend_store_record(&f.store, s, &in);
  }
  trend_store_shift(&f.store, 100);
  TEST_ASSERT_EQUAL_INT64(107, f.store.lastSlot);
  TEST_ASSERT_EQUAL_INT64(105, trend_store_first_slot(&f.store));
  for (int64_t s = 5; s <= 7; s++)
    TEST_ASSERT_EQUAL_INT16(tagged(s).v[TREND_SKIN],
                            trend_store_value(&f.store, TREND_SKIN, s + 100));
  TrendSample out;
  TEST_ASSERT_FALSE(trend_store_get(&f.store, 5, &out));
  // And writing can go on right after.
  const TrendSample next = tagged(108);
  TEST_ASSERT_TRUE(trend_store_record(&f.store, 108, &next));
  TEST_ASSERT_EQUAL_INT(4, f.store.count);
}

void test_shift_backwards_is_allowed(void) {
  Fixture f;
  const TrendSample a = tagged(500);
  trend_store_record(&f.store, 500, &a);
  trend_store_shift(&f.store, -450);
  TEST_ASSERT_EQUAL_INT64(50, f.store.lastSlot);
  TEST_ASSERT_EQUAL_INT16(a.v[TREND_AIR], trend_store_value(&f.store, TREND_AIR, 50));
}

void test_clear_empties_the_store(void) {
  Fixture f;
  const TrendSample a = tagged(7);
  trend_store_record(&f.store, 7, &a);
  trend_store_clear(&f.store);
  TEST_ASSERT_EQUAL_INT(0, f.store.count);
  TrendSample out;
  TEST_ASSERT_FALSE(trend_store_get(&f.store, 7, &out));
  // After clearing, any slot is acceptable again (no lastSlot remains).
  TEST_ASSERT_TRUE(trend_store_record(&f.store, 3, &a));
}

void test_tenths_rounds_and_flags_no_data(void) {
  TEST_ASSERT_EQUAL_INT16(367, trend_tenths(36.7f, true));
  TEST_ASSERT_EQUAL_INT16(367, trend_tenths(36.74f, true));
  TEST_ASSERT_EQUAL_INT16(-25, trend_tenths(-2.5f, true));
  TEST_ASSERT_EQUAL_INT16(0, trend_tenths(0.0f, true));
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_tenths(36.7f, false));
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_tenths(NAN, true));
}

// The sentinel of the board (-999.0) or any absurd value cannot slip in as
// "no data" nor overflow: it saturates within the readable range.
void test_tenths_saturates_and_never_collides_with_no_data(void) {
  TEST_ASSERT_EQUAL_INT16(32767, trend_tenths(99999.0f, true));
  TEST_ASSERT_EQUAL_INT16(-32767, trend_tenths(-99999.0f, true));
  TEST_ASSERT_NOT_EQUAL(TREND_NO_DATA, trend_tenths(-99999.0f, true));
  // An infinity is not a reading: "no data", not a saturation.
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_tenths(INFINITY, true));
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, trend_tenths(-INFINITY, true));
}

void test_empty_sample_is_all_no_data(void) {
  const TrendSample s = trend_empty_sample();
  for (int i = 0; i < TREND_SERIES; i++) TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, s.v[i]);
}

// ---- generation of the ring ----

// The steps of this case that prepend a block are not ported (D7b).
void test_gen_changes_on_every_visible_mutation_and_only_then(void) {
  Fixture f;
  const uint32_t g0 = f.store.gen;
  const TrendSample a = tagged(1);
  TEST_ASSERT_TRUE(trend_store_record(&f.store, 10, &a));
  const uint32_t g1 = f.store.gen;
  TEST_ASSERT_NOT_EQUAL(g0, g1);
  TEST_ASSERT_FALSE(trend_store_record(&f.store, 10, &a));  // rejected
  TEST_ASSERT_EQUAL_UINT32(g1, f.store.gen);
  trend_store_shift(&f.store, 5);
  const uint32_t g2 = f.store.gen;
  TEST_ASSERT_NOT_EQUAL(g1, g2);
  trend_store_clear(&f.store);
  TEST_ASSERT_NOT_EQUAL(g2, f.store.gen);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_gen_changes_on_every_visible_mutation_and_only_then);
  RUN_TEST(test_bytes_is_six_planar_series);
  RUN_TEST(test_empty_store_reads_nothing);
  RUN_TEST(test_first_record_is_readable_in_all_series);
  RUN_TEST(test_consecutive_slots_do_not_fill_gaps);
  RUN_TEST(test_gap_is_filled_with_no_data_in_every_series);
  RUN_TEST(test_repeated_or_older_slot_is_ignored);
  RUN_TEST(test_ring_wraps_keeping_only_the_most_recent);
  RUN_TEST(test_gap_larger_than_capacity_leaves_only_no_data_before_the_sample);
  RUN_TEST(test_shift_relabels_without_moving_data);
  RUN_TEST(test_shift_backwards_is_allowed);
  RUN_TEST(test_clear_empties_the_store);
  RUN_TEST(test_tenths_rounds_and_flags_no_data);
  RUN_TEST(test_tenths_saturates_and_never_collides_with_no_data);
  RUN_TEST(test_empty_sample_is_all_no_data);
  return UNITY_END();
}
