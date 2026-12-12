// Fan speed from tachometer periods (fan_speed.h), with the edge filter of
// the logic (fan_tach.h) in front, as the motherBoard chains them.
#include <unity.h>

#include "fan_speed.h"
#include "modules/control/fan_tach.h"

void setUp(void) {}
void tearDown(void) {}

namespace {
// Full period of a fan at `rpm`, with the conversion of the current firmware.
uint32_t periodFor(double rpm) { return static_cast<uint32_t>(2.0 * kFanRpmConversion / rpm); }
} // namespace

void test_stopped_at_start(void)
{
  FanSpeed f;
  f.tick(5000);
  TEST_ASSERT_EQUAL_DOUBLE(0.0, f.rpm());
  TEST_ASSERT_FALSE(f.spinning());
}

void test_first_period_gives_its_speed(void)
{
  FanSpeed f;
  f.period(periodFor(3000.0), 100);
  TEST_ASSERT_DOUBLE_WITHIN(1.0, 3000.0, f.rpm());
}

void test_steady_speed(void)
{
  FanSpeed f;
  uint32_t t = 0;
  for (int i = 0; i < 300; i++) {
    t += 9;
    f.period(periodFor(3000.0), t);
  }
  TEST_ASSERT_DOUBLE_WITHIN(1.0, 3000.0, f.rpm());
}

void test_one_odd_period_is_smoothed(void)
{
  FanSpeed f;
  for (int i = 0; i < 50; i++) {
    f.period(periodFor(3000.0), i * 9);
  }
  f.period(periodFor(6000.0), 460);
  TEST_ASSERT_TRUE(f.rpm() < 3100.0);
}

void test_timeout_gives_zero(void)
{
  FanSpeed f;
  f.period(periodFor(3000.0), 100);
  f.tick(1100);
  TEST_ASSERT_TRUE(f.spinning());
  f.tick(1101);
  TEST_ASSERT_FALSE(f.spinning());
  TEST_ASSERT_EQUAL_DOUBLE(0.0, f.rpm());
}

// The first period after a stop pairs with the last edge before it: dropped,
// and the speed stays 0 until a real period arrives.
void test_long_period_dropped(void)
{
  FanSpeed f;
  f.period(2000000u, 100);
  TEST_ASSERT_EQUAL_UINT32(1, f.dropped());
  TEST_ASSERT_FALSE(f.spinning());
  f.period(0, 200);
  TEST_ASSERT_EQUAL_UINT32(2, f.dropped());
}

// After a stop the filter starts again on the new speed, not on the old one.
void test_restart_after_stop(void)
{
  FanSpeed f;
  for (int i = 0; i < 100; i++) {
    f.period(periodFor(5000.0), i * 5);
  }
  f.tick(2000);
  f.period(periodFor(2000.0), 2100);
  TEST_ASSERT_DOUBLE_WITHIN(1.0, 2000.0, f.rpm());
}

// The chain of the board: edges -> fan_tach_edge -> FanSpeed. A glitch of a
// few microseconds (the heater switching, unit 363) does not change the speed.
void test_edges_with_glitch(void)
{
  FanTach tach;
  fan_tach_init(&tach);
  FanSpeed f;
  const uint32_t p = periodFor(3000.0);
  uint32_t t_us = 1000;
  for (int i = 0; i < 40; i++) {
    uint32_t period = fan_tach_edge(&tach, true, t_us, kFanMinPeriodUs);
    if (period) {
      f.period(period, t_us / 1000);
    }
    // A spurious rise 30 us later: the settled level is still high.
    period = fan_tach_edge(&tach, true, t_us + 30, kFanMinPeriodUs);
    TEST_ASSERT_EQUAL_UINT32(0, period);
    fan_tach_edge(&tach, false, t_us + p / 2, kFanMinPeriodUs);
    t_us += p;
  }
  TEST_ASSERT_DOUBLE_WITHIN(1.0, 3000.0, f.rpm());
  TEST_ASSERT_EQUAL_UINT32(40, tach.glitches);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_stopped_at_start);
  RUN_TEST(test_first_period_gives_its_speed);
  RUN_TEST(test_steady_speed);
  RUN_TEST(test_one_odd_period_is_smoothed);
  RUN_TEST(test_timeout_gives_zero);
  RUN_TEST(test_long_period_dropped);
  RUN_TEST(test_restart_after_stop);
  RUN_TEST(test_edges_with_glitch);
  return UNITY_END();
}
