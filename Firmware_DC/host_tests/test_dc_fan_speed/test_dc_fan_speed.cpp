// Fan speed from tachometer periods (fan_speed.h), with the edge filter of
// the logic (fan_tach.h) in front, as the motherBoard chains them.
#include <cmath>
#include <initializer_list>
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

// Spin-up from standstill: the filter starts on the first, long period and
// rings as the periods shorten. No speed beyond what a real fan can do is
// published, and none while the fan turns is zero (review of PR #62, B-2).
void test_a_spin_up_never_gives_an_absurd_speed(void)
{
  // The reading follows the real speed through a spin-up, never far above
  // it (the review measured 2.3 to 8 times with the filter left ringing).
  for (double target : {4000.0, 2500.0, 1200.0}) {
    for (double tau_s : {0.2, 0.5, 1.0, 2.0}) {
      FanSpeed f;
      double t_s       = 0.0;
      double worst     = 0.0;
      double min       = 1e9;
      for (int i = 0; i < 3000; i++) {
        // Exponential rise from some 150 rpm.
        const double rpm = 150.0 + (target - 150.0) * (1.0 - std::exp(-t_s / tau_s));
        const uint32_t p = periodFor(rpm);
        t_s += p / 1e6;
        f.period(p, static_cast<uint32_t>(t_s * 1000.0));
        worst = (f.rpm() / rpm) > worst ? f.rpm() / rpm : worst;
        min   = f.rpm() < min ? f.rpm() : min;
      }
      TEST_ASSERT_TRUE_MESSAGE(worst <= 1.1, "reading far above the real speed during the spin-up");
      TEST_ASSERT_TRUE(f.rpm() <= kFanMaxPlausibleRpm);
      TEST_ASSERT_TRUE(min > 0.0);
      TEST_ASSERT_DOUBLE_WITHIN(target * 0.005, target, f.rpm()); // settled
    }
  }
}

// One odd period at a steady speed is still smoothed, not published.
void test_a_single_odd_period_is_smoothed(void)
{
  FanSpeed f;
  uint32_t now = 0;
  for (int i = 0; i < 500; i++) {
    now += 12;
    f.period(periodFor(2500.0), now);
  }
  f.period(periodFor(2500.0 * 1.4), now + 12);
  TEST_ASSERT_DOUBLE_WITHIN(60.0, 2500.0, f.rpm());
  for (int i = 0; i < 50; i++) {
    f.period(periodFor(2500.0), now + 24 + 12 * i);
    TEST_ASSERT_DOUBLE_WITHIN(60.0, 2500.0, f.rpm());
  }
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
  RUN_TEST(test_a_spin_up_never_gives_an_absurd_speed);
  RUN_TEST(test_a_single_odd_period_is_smoothed);
  RUN_TEST(test_timeout_gives_zero);
  RUN_TEST(test_long_period_dropped);
  RUN_TEST(test_restart_after_stop);
  RUN_TEST(test_edges_with_glitch);
  return UNITY_END();
}
