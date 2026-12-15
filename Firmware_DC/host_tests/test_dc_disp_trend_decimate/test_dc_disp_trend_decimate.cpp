// Windows and min/max decimation of the 24 h trend of the display (stage D7,
// disp_trend_decimate of incunest_dc_display_logic): the cases of
// test_trend_decimate of the current display.
#include <unity.h>

#include <vector>

#include "disp_trend_decimate.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

// A ring of 24 h, as in the firmware.
struct Fixture {
  std::vector<int16_t> block;
  TrendStore store;
  Fixture() : block(trend_store_bytes(TREND_CAPACITY) / 2) {
    trend_store_init(&store, block.data(), TREND_CAPACITY);
  }
  // Writes `v` in the air series at `slot` (the others, no data).
  void put(int64_t slot, int16_t v) {
    TrendSample s = trend_empty_sample();
    s.v[TREND_AIR] = v;
    TEST_ASSERT_TRUE(trend_store_record(&store, slot, &s));
  }
};

int64_t floorMod(int64_t a, int64_t m) { return ((a % m) + m) % m; }

}  // namespace

void test_window_slots_are_4_12_and_24_hours(void) {
  TEST_ASSERT_EQUAL_INT(1440, trend_window_slots(0));
  TEST_ASSERT_EQUAL_INT(4320, trend_window_slots(1));
  TEST_ASSERT_EQUAL_INT(8640, trend_window_slots(2));
  TEST_ASSERT_EQUAL_INT(1440, trend_window_slots(-1));
  TEST_ASSERT_EQUAL_INT(1440, trend_window_slots(3));
}

void test_chart_geometry_is_constant_across_windows(void) {
  TEST_ASSERT_EQUAL_INT(721, TREND_BUCKETS);
  TEST_ASSERT_EQUAL_INT(1442, TREND_CHART_POINTS);
  for (int idx = 0; idx < TREND_WINDOW_COUNT; idx++) {
    const TrendWindow w = trend_window_plan(500000, idx);
    TEST_ASSERT_EQUAL_INT(TREND_BUCKETS, w.buckets);
    TEST_ASSERT_EQUAL_INT(trend_window_slots(idx) / TREND_BASE_BUCKETS,
                          w.slotsPerBucket);
    TEST_ASSERT_EQUAL_INT64((int64_t)w.buckets * w.slotsPerBucket, w.totalSlots);
  }
  TEST_ASSERT_EQUAL_INT(2, trend_window_plan(500000, 0).slotsPerBucket);
  TEST_ASSERT_EQUAL_INT(6, trend_window_plan(500000, 1).slotsPerBucket);
  TEST_ASSERT_EQUAL_INT(12, trend_window_plan(500000, 2).slotsPerBucket);
}

void test_window_covers_now_and_the_whole_requested_span(void) {
  for (int idx = 0; idx < TREND_WINDOW_COUNT; idx++) {
    for (int64_t now = 170000000; now < 170000040; now++) {
      const TrendWindow w = trend_window_plan(now, idx);
      // "now" fits inside the axis...
      TEST_ASSERT_TRUE(w.startSlot + w.totalSlots > now);
      // ...and the axis covers at least the slots asked for.
      TEST_ASSERT_TRUE(w.startSlot <= now - trend_window_slots(idx) + 1);
    }
  }
}

void test_bucket_boundaries_are_aligned_to_absolute_multiples(void) {
  for (int idx = 0; idx < TREND_WINDOW_COUNT; idx++) {
    for (int64_t now = 170000000; now < 170000040; now++) {
      const TrendWindow w = trend_window_plan(now, idx);
      TEST_ASSERT_EQUAL_INT64(0, floorMod(w.startSlot, w.slotsPerBucket));
    }
  }
}

// If the boundaries followed "now", each new slot would change the content of
// all the buckets and the trace would flicker on redraw.
void test_start_only_moves_when_a_bucket_boundary_is_crossed(void) {
  const TrendWindow base = trend_window_plan(170000000, 2);  // 12 slots/bucket
  int changes = 0;
  int64_t prev = base.startSlot;
  for (int64_t now = 170000000; now < 170000000 + 48; now++) {
    const TrendWindow w = trend_window_plan(now, 2);
    if (w.startSlot != prev) {
      changes++;
      TEST_ASSERT_EQUAL_INT64(prev + 12, w.startSlot);
      prev = w.startSlot;
    }
  }
  TEST_ASSERT_EQUAL_INT(4, changes);  // 48 slots = 4 buckets of 12
}

void test_plan_works_with_small_monotonic_slots_before_time(void) {
  // Just booted and without time: now - n + 1 is negative.
  const TrendWindow w = trend_window_plan(100, 2);
  TEST_ASSERT_TRUE(w.startSlot < 0);
  TEST_ASSERT_EQUAL_INT64(0, floorMod(w.startSlot, w.slotsPerBucket));
  TEST_ASSERT_TRUE(w.startSlot + w.totalSlots > 100);
  TEST_ASSERT_TRUE(w.startSlot <= 100 - 8640 + 1);
}

void test_a_lone_spike_survives_24h_decimation(void) {
  Fixture f;
  const TrendWindow w = trend_window_plan(1000, 2);
  // One particular bucket, the 700th: 12 slots at 300 with a 400 in the 5th.
  const int64_t b0 = w.startSlot + 700 * 12;
  // The slots before it without data (gap) and then the bucket.
  for (int64_t s = b0; s < b0 + 12; s++) f.put(s, s == b0 + 5 ? 400 : 300);
  std::vector<int16_t> out(TREND_CHART_POINTS);
  trend_decimate(&f.store, TREND_AIR, &w, out.data());
  // Minimum (300, first occurrence: idx 0) before maximum (400, idx 5).
  TEST_ASSERT_EQUAL_INT16(300, out[2 * 700]);
  TEST_ASSERT_EQUAL_INT16(400, out[2 * 700 + 1]);
}

void test_points_keep_the_order_in_which_extremes_happened(void) {
  Fixture f;
  const TrendWindow w = trend_window_plan(1000, 2);
  const int64_t b0 = w.startSlot + 700 * 12;
  // Peak at the start and a fall afterwards: the maximum happens before the
  // minimum.
  for (int64_t s = b0; s < b0 + 12; s++) f.put(s, s == b0 ? 400 : 300);
  std::vector<int16_t> out(TREND_CHART_POINTS);
  trend_decimate(&f.store, TREND_AIR, &w, out.data());
  TEST_ASSERT_EQUAL_INT16(400, out[2 * 700]);
  TEST_ASSERT_EQUAL_INT16(300, out[2 * 700 + 1]);
}

void test_4h_window_reproduces_the_data_in_time_order(void) {
  Fixture f;
  const TrendWindow w = trend_window_plan(1000, 0);  // 2 slots per bucket
  const int64_t b0 = w.startSlot + 100 * 2;
  f.put(b0, 350);      // rises
  f.put(b0 + 1, 360);
  f.put(b0 + 2, 380);  // falls
  f.put(b0 + 3, 370);
  f.put(b0 + 4, 365);  // equal
  f.put(b0 + 5, 365);
  std::vector<int16_t> out(TREND_CHART_POINTS);
  trend_decimate(&f.store, TREND_AIR, &w, out.data());
  const int16_t expect[] = {350, 360, 380, 370, 365, 365};
  for (int i = 0; i < 6; i++) TEST_ASSERT_EQUAL_INT16(expect[i], out[2 * 100 + i]);
}

void test_bucket_without_data_emits_no_data_in_both_points(void) {
  Fixture f;
  const TrendWindow w = trend_window_plan(1000, 2);
  f.put(w.startSlot + 300 * 12, 310);  // one bucket with data; the rest, nothing
  std::vector<int16_t> out(TREND_CHART_POINTS, 123);
  trend_decimate(&f.store, TREND_AIR, &w, out.data());
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, out[2 * 299]);
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, out[2 * 299 + 1]);
  TEST_ASSERT_EQUAL_INT16(310, out[2 * 300]);
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, out[2 * 301]);
}

void test_partial_bucket_uses_only_the_valid_slots(void) {
  Fixture f;
  const TrendWindow w = trend_window_plan(1000, 2);
  const int64_t b0 = w.startSlot + 500 * 12;
  // Only 2 of the 12 slots have data; the rest, no data in between.
  TrendSample a = trend_empty_sample();
  a.v[TREND_AIR] = 305;
  TrendSample b = trend_empty_sample();
  b.v[TREND_AIR] = 295;
  trend_store_record(&f.store, b0 + 2, &a);
  trend_store_record(&f.store, b0 + 9, &b);
  std::vector<int16_t> out(TREND_CHART_POINTS);
  trend_decimate(&f.store, TREND_AIR, &w, out.data());
  // max (305) happens before min (295).
  TEST_ASSERT_EQUAL_INT16(305, out[2 * 500]);
  TEST_ASSERT_EQUAL_INT16(295, out[2 * 500 + 1]);
}

void test_single_valid_slot_gives_that_value_twice(void) {
  Fixture f;
  const TrendWindow w = trend_window_plan(1000, 1);  // 6 slots per bucket
  f.put(w.startSlot + 40 * 6 + 3, 333);
  std::vector<int16_t> out(TREND_CHART_POINTS);
  trend_decimate(&f.store, TREND_AIR, &w, out.data());
  TEST_ASSERT_EQUAL_INT16(333, out[2 * 40]);
  TEST_ASSERT_EQUAL_INT16(333, out[2 * 40 + 1]);
}

void test_each_series_decimates_independently(void) {
  Fixture f;
  const TrendWindow w = trend_window_plan(1000, 0);
  TrendSample s = trend_empty_sample();
  s.v[TREND_AIR] = 360;
  s.v[TREND_SP_AIR] = 370;
  trend_store_record(&f.store, w.startSlot + 50 * 2, &s);
  std::vector<int16_t> air(TREND_CHART_POINTS), sp(TREND_CHART_POINTS),
      skin(TREND_CHART_POINTS);
  trend_decimate(&f.store, TREND_AIR, &w, air.data());
  trend_decimate(&f.store, TREND_SP_AIR, &w, sp.data());
  trend_decimate(&f.store, TREND_SKIN, &w, skin.data());
  TEST_ASSERT_EQUAL_INT16(360, air[100]);
  TEST_ASSERT_EQUAL_INT16(370, sp[100]);
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, skin[100]);
}

void test_data_older_than_the_ring_or_in_the_future_is_no_data(void) {
  Fixture f;
  const TrendWindow w = trend_window_plan(100000, 2);
  // Only the last 5 slots of the window have data.
  for (int64_t s = 99995; s <= 100000; s++) f.put(s, 300);
  std::vector<int16_t> out(TREND_CHART_POINTS);
  trend_decimate(&f.store, TREND_AIR, &w, out.data());
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, out[0]);
  TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, out[2 * 360]);
  // The bucket that contains 100000 has data; the last one (partial bucket on
  // the right) may not have any if "now" falls in the one before last.
  const int bNow = (int)((100000 - w.startSlot) / w.slotsPerBucket);
  TEST_ASSERT_EQUAL_INT16(300, out[2 * bNow]);
}

void test_empty_store_decimates_to_all_no_data(void) {
  Fixture f;
  const TrendWindow w = trend_window_plan(1000, 0);
  std::vector<int16_t> out(TREND_CHART_POINTS, 7);
  trend_decimate(&f.store, TREND_AIR, &w, out.data());
  for (int i = 0; i < TREND_CHART_POINTS; i++)
    TEST_ASSERT_EQUAL_INT16(TREND_NO_DATA, out[i]);
}

int main(void) {
  UNITY_BEGIN();
  RUN_TEST(test_window_slots_are_4_12_and_24_hours);
  RUN_TEST(test_chart_geometry_is_constant_across_windows);
  RUN_TEST(test_window_covers_now_and_the_whole_requested_span);
  RUN_TEST(test_bucket_boundaries_are_aligned_to_absolute_multiples);
  RUN_TEST(test_start_only_moves_when_a_bucket_boundary_is_crossed);
  RUN_TEST(test_plan_works_with_small_monotonic_slots_before_time);
  RUN_TEST(test_a_lone_spike_survives_24h_decimation);
  RUN_TEST(test_points_keep_the_order_in_which_extremes_happened);
  RUN_TEST(test_4h_window_reproduces_the_data_in_time_order);
  RUN_TEST(test_bucket_without_data_emits_no_data_in_both_points);
  RUN_TEST(test_partial_bucket_uses_only_the_valid_slots);
  RUN_TEST(test_single_valid_slot_gives_that_value_twice);
  RUN_TEST(test_each_series_decimates_independently);
  RUN_TEST(test_data_older_than_the_ring_or_in_the_future_is_no_data);
  RUN_TEST(test_empty_store_decimates_to_all_no_data);
  return UNITY_END();
}
