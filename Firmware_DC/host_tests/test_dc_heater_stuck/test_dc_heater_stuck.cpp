// A heater that takes current while ordered off, as pure logic
// (heater_stuck.h, finding PRB-86).
#include <cmath>

#include <unity.h>

#include "heater_stuck.h"

namespace {

constexpr uint32_t kTick   = 10;    // period of the control task
constexpr uint32_t kSample = 200;   // period of the readings of the current
constexpr uint32_t kT0     = 10000; // the control never starts at time 0
constexpr float kIdleA     = 0.33f; // fan on, heater off (measured 2026-12-20)
constexpr float kHeatingA  = 6.8f;  // heater at 80 % (measured 2026-12-20)

// The control task every 10 ms, with a new reading of the current every 200 ms.
struct Rig {
  HeaterStuckDetector det;
  HeaterStuckInputs in = {};
  uint32_t t           = kT0;
  uint32_t steps       = 0;

  Rig()
  {
    in.heater_off  = true;
    in.current_seq = 1;
    in.current_a   = kIdleA;
  }

  bool step(void)
  {
    if (steps++ % (kSample / kTick) == 0) {
      in.current_seq++;
    }
    const bool tripped = det.update(in, t);
    t += kTick;
    return tripped;
  }

  // Returns the time gone by, in ms, until it trips; 0 if it does not.
  uint32_t run(uint32_t ms)
  {
    const uint32_t start = t;
    for (const uint32_t end = t + ms; t != end;) {
      if (step()) {
        return t - start;
      }
    }
    return 0;
  }
};

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_the_loads_without_the_heater_never_trip_it(void)
{
  Rig rig;
  TEST_ASSERT_EQUAL_UINT32(0, rig.run(60000));
  // Lamp, humidifier and the other boards on top: still under the limit.
  rig.in.current_a = 2.4f;
  TEST_ASSERT_EQUAL_UINT32(0, rig.run(60000));
  TEST_ASSERT_FALSE(rig.det.tripped());
}

void test_the_current_of_the_heater_with_duty_zero_trips_it(void)
{
  Rig rig;
  rig.run(5000);
  rig.in.current_a = kHeatingA;
  const uint32_t took = rig.run(5000);
  TEST_ASSERT_NOT_EQUAL(0, took);
  // Five readings, one every 200 ms.
  TEST_ASSERT_UINT32_WITHIN(kSample, kHeaterStuckSamples * kSample, took);
  TEST_ASSERT_TRUE(rig.det.tripped());
  TEST_ASSERT_EQUAL_FLOAT(kHeatingA, rig.det.tripAmps());
}

void test_the_limit_itself_is_not_above_the_limit(void)
{
  Rig rig;
  rig.in.current_a = kHeaterStuckAmps;
  TEST_ASSERT_EQUAL_UINT32(0, rig.run(30000));
  rig.in.current_a = kHeaterStuckAmps + 0.05f;
  TEST_ASSERT_NOT_EQUAL(0, rig.run(30000));
}

void test_a_heater_that_is_on_is_not_looked_at(void)
{
  Rig rig;
  rig.in.heater_off = false;
  rig.in.current_a  = kHeatingA;
  TEST_ASSERT_EQUAL_UINT32(0, rig.run(60000));
}

void test_after_a_switch_off_the_readings_have_time_to_settle(void)
{
  Rig rig;
  rig.in.heater_off = false;
  rig.in.current_a  = kHeatingA;
  rig.run(10000);
  // Off now, and the monitor still gives the current of before for a while.
  rig.in.heater_off = true;
  TEST_ASSERT_EQUAL_UINT32(0, rig.run(kHeaterStuckSettleMs));
  rig.in.current_a = kIdleA;
  TEST_ASSERT_EQUAL_UINT32(0, rig.run(60000));
}

void test_a_heater_that_stays_on_after_the_switch_off_trips_it(void)
{
  Rig rig;
  rig.in.heater_off = false;
  rig.in.current_a  = kHeatingA;
  rig.run(10000);
  rig.in.heater_off = true; // and the current does not go down
  const uint32_t took = rig.run(10000);
  TEST_ASSERT_NOT_EQUAL(0, took);
  TEST_ASSERT_TRUE(took >= kHeaterStuckSettleMs + (kHeaterStuckSamples - 1) * kSample);
  TEST_ASSERT_TRUE(took <= kHeaterStuckSettleMs + (kHeaterStuckSamples + 1) * kSample);
}

void test_a_regulating_heater_that_goes_on_and_off_does_not_trip_it(void)
{
  // The control writes duty 0 for a second and heats for a second, on and
  // on: every switch-off starts the settling again.
  Rig rig;
  for (int i = 0; i < 100; i++) {
    rig.in.heater_off = false;
    rig.in.current_a  = kHeatingA;
    TEST_ASSERT_EQUAL_UINT32(0, rig.run(1000));
    rig.in.heater_off = true;
    TEST_ASSERT_EQUAL_UINT32(0, rig.run(400));
    rig.in.current_a = kIdleA;
    TEST_ASSERT_EQUAL_UINT32(0, rig.run(600));
  }
}

void test_one_reading_under_the_limit_starts_the_count_again(void)
{
  Rig rig;
  rig.run(5000);
  for (int i = 0; i < 20; i++) {
    rig.in.current_a = kHeatingA;
    TEST_ASSERT_EQUAL_UINT32(0, rig.run((kHeaterStuckSamples - 1) * kSample));
    rig.in.current_a = kIdleA;
    TEST_ASSERT_EQUAL_UINT32(0, rig.run(kSample));
  }
}

void test_the_same_reading_is_not_counted_twice(void)
{
  // The monitor stopped answering with a high value left behind.
  HeaterStuckDetector det;
  HeaterStuckInputs in = {};
  in.heater_off        = true;
  in.current_seq       = 7;
  in.current_a         = kHeatingA;
  for (uint32_t t = kT0; t < kT0 + 60000; t += kTick) {
    TEST_ASSERT_FALSE(det.update(in, t));
  }
}

void test_what_is_not_a_number_is_not_a_current(void)
{
  Rig rig;
  rig.run(5000);
  rig.in.current_a = NAN;
  TEST_ASSERT_EQUAL_UINT32(0, rig.run(30000));
  rig.in.current_a = INFINITY;
  TEST_ASSERT_EQUAL_UINT32(0, rig.run(30000));
}

void test_once_tripped_it_stays_tripped_with_the_current_gone(void)
{
  Rig rig;
  rig.run(5000);
  rig.in.current_a = kHeatingA;
  TEST_ASSERT_NOT_EQUAL(0, rig.run(5000));
  // The enable opens: no current any more, and the heater may even be
  // ordered on.
  rig.in.current_a = 0.2f;
  for (int i = 0; i < 1000; i++) {
    TEST_ASSERT_TRUE(rig.step());
  }
  rig.in.heater_off = false;
  for (int i = 0; i < 1000; i++) {
    TEST_ASSERT_TRUE(rig.step());
  }
  rig.det.reset();
  TEST_ASSERT_FALSE(rig.det.tripped());
  TEST_ASSERT_EQUAL_FLOAT(0.0f, rig.det.tripAmps());
}

void test_the_bench_can_trip_it_without_any_current(void)
{
  Rig rig;
  rig.det.trip();
  TEST_ASSERT_TRUE(rig.step());
  TEST_ASSERT_EQUAL_FLOAT(0.0f, rig.det.tripAmps());
}

void test_it_works_across_the_wrap_of_the_clock(void)
{
  Rig rig;
  rig.t = 0u - 1000u; // the clock wraps while the readings settle
  rig.in.current_a = kHeatingA;
  const uint32_t took = rig.run(10000);
  TEST_ASSERT_NOT_EQUAL(0, took);
  TEST_ASSERT_TRUE(took <= kHeaterStuckSettleMs + (kHeaterStuckSamples + 1) * kSample);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_loads_without_the_heater_never_trip_it);
  RUN_TEST(test_the_current_of_the_heater_with_duty_zero_trips_it);
  RUN_TEST(test_the_limit_itself_is_not_above_the_limit);
  RUN_TEST(test_a_heater_that_is_on_is_not_looked_at);
  RUN_TEST(test_after_a_switch_off_the_readings_have_time_to_settle);
  RUN_TEST(test_a_heater_that_stays_on_after_the_switch_off_trips_it);
  RUN_TEST(test_a_regulating_heater_that_goes_on_and_off_does_not_trip_it);
  RUN_TEST(test_one_reading_under_the_limit_starts_the_count_again);
  RUN_TEST(test_the_same_reading_is_not_counted_twice);
  RUN_TEST(test_what_is_not_a_number_is_not_a_current);
  RUN_TEST(test_once_tripped_it_stays_tripped_with_the_current_gone);
  RUN_TEST(test_the_bench_can_trip_it_without_any_current);
  RUN_TEST(test_it_works_across_the_wrap_of_the_clock);
  return UNITY_END();
}
