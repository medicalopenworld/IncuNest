// The start-up test of the fan (fan_selftest.h), stepped as the control task
// does: every 10 ms, with a new current sample every 200 ms.
#include <cmath>
#include <unity.h>

#include "fan_selftest.h"

namespace {

constexpr uint32_t kTick     = 10;
constexpr uint32_t kSampleMs = 200;

FanSetup storedSetup(bool pid_enabled = true)
{
  FanSetup s     = {};
  s.has_feedback = false; // what the test decides, not what it starts from
  s.pid_enabled  = pid_enabled;
  s.ctl_pwm      = 130;
  s.supply_pwm   = 255;
  return s;
}

// A fan and its current monitor, as simple as the test needs them.
struct Bench {
  float offset_a  = 0.002f; // what the monitor reads with the fan off
  float fan_a     = 0.13f;  // what the fan draws when it has supply
  bool has_tach   = true;
  double rpm_per_duty = 4000.0 / 130.0;
  bool monitor    = true;

  uint32_t seq    = 0;
  float amps      = 0.0f;
  double rpm      = 0.0;

  FanTestInputs step(const FanTestDrive &d, uint32_t now_ms)
  {
    const bool on = d.supply_duty > 0;
    if (monitor && now_ms % kSampleMs == 0) {
      amps = offset_a + (on ? fan_a : 0.0f);
      ++seq;
    }
    rpm = (on && has_tach) ? rpm_per_duty * static_cast<double>(d.ctl_duty) : 0.0;
    FanTestInputs in = {};
    in.amps_seq      = seq;
    in.amps          = amps;
    in.rpm           = rpm;
    return in;
  }
};

struct Run {
  FanTestReport report;
  uint32_t took_ms;
  uint32_t on_ms;        // time with the fan supplied
  uint32_t max_ctl;
  bool on_at_the_end;
};

Run runTest(Bench &bench, const FanSetup &setup, uint32_t start_ms = 1000)
{
  FanSelfTest test;
  test.start(setup, start_ms);
  Run r           = {};
  FanTestDrive d  = {};
  uint32_t now    = start_ms;
  // Counted as time gone, so a start close to the wrap of the clock works.
  for (; static_cast<uint32_t>(now - start_ms) < 30000 && test.running(); now += kTick) {
    d = test.update(bench.step(d, now), now);
    if (d.supply_duty > 0) {
      r.on_ms += kTick;
    }
    r.max_ctl = (d.ctl_duty > r.max_ctl) ? d.ctl_duty : r.max_ctl;
  }
  r.report        = test.report();
  r.took_ms       = now - start_ms;
  r.on_at_the_end = d.supply_duty > 0 || d.ctl_duty > 0 || d.running;
  return r;
}

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_idle_until_started(void)
{
  FanSelfTest test;
  TEST_ASSERT_FALSE(test.running());
  FanTestInputs in     = {};
  const FanTestDrive d = test.update(in, 500);
  TEST_ASSERT_FALSE(d.running);
  TEST_ASSERT_EQUAL_UINT32(0, d.supply_duty);
  TEST_ASSERT_EQUAL_UINT32(0, d.ctl_duty);
  TEST_ASSERT_FALSE(test.report().done);
}

void test_fan_with_tachometer_passes_and_checks_the_loop(void)
{
  Bench bench;
  const Run r = runTest(bench, storedSetup());
  TEST_ASSERT_TRUE(r.report.done);
  TEST_ASSERT_FALSE(r.report.fanFailure());
  TEST_ASSERT_TRUE(r.report.feedback_decided);
  TEST_ASSERT_TRUE(r.report.has_feedback);
  TEST_ASSERT_TRUE(r.report.loop_checked);
  TEST_ASSERT_FALSE(r.report.outlet_blocked);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.002f, r.report.offset_a);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.13f, r.report.amps);
  TEST_ASSERT_DOUBLE_WITHIN(1.0, 4000.0, r.report.rpm);
  TEST_ASSERT_DOUBLE_WITHIN(15.0, 130.0, r.report.loop_duty);
  TEST_ASSERT_FALSE(r.on_at_the_end);
  // Offset 0.6 s, current 2.2 s (ten samples), tachometer 2 s, loop 2 s.
  TEST_ASSERT_UINT32_WITHIN(600, 6800, r.took_ms);
}

// Finding PRB-51: the current firmware takes this unit as "without tachometer"
// and never watches its fan again. Here the tachometer is mandatory.
void test_no_speed_reading_is_a_fan_failure(void)
{
  Bench bench;
  bench.has_tach = false; // a two-wire fan, or a tachometer wire that broke
  const Run r = runTest(bench, storedSetup());
  TEST_ASSERT_TRUE(r.report.done);
  TEST_ASSERT_TRUE(r.report.fanFailure());
  TEST_ASSERT_TRUE(r.report.feedback_decided);
  TEST_ASSERT_FALSE(r.report.has_feedback);
  TEST_ASSERT_TRUE(r.report.rpm_low);
  TEST_ASSERT_FALSE(r.report.loop_checked);
  TEST_ASSERT_FALSE(r.report.outlet_blocked);
  TEST_ASSERT_EQUAL_UINT32(130, r.max_ctl); // the loop was never closed
  TEST_ASSERT_FALSE(r.on_at_the_end);
}

void test_no_fan_declares_the_failure_and_decides_nothing_about_the_tachometer(void)
{
  Bench bench;
  bench.fan_a = 0.0f;
  const Run r = runTest(bench, storedSetup());
  TEST_ASSERT_TRUE(r.report.done);
  TEST_ASSERT_TRUE(r.report.current_low);
  TEST_ASSERT_TRUE(r.report.fanFailure());
  // What the unit had stored about its tachometer is left alone.
  TEST_ASSERT_FALSE(r.report.feedback_decided);
  TEST_ASSERT_FALSE(r.on_at_the_end);
  // It waited the whole time for a current that never came.
  TEST_ASSERT_UINT32_WITHIN(300, 600 + kFanTestCurrentMaxMs, r.took_ms);
}

void test_current_just_inside_the_limits_passes(void)
{
  Bench low;
  low.fan_a = 0.031f;
  TEST_ASSERT_FALSE(runTest(low, storedSetup()).report.fanFailure());
  Bench high;
  high.fan_a = 0.79f;
  TEST_ASSERT_FALSE(runTest(high, storedSetup()).report.fanFailure());
}

void test_overcurrent_ends_at_the_second_reading(void)
{
  Bench bench;
  bench.fan_a = 1.5f;
  const Run r = runTest(bench, storedSetup());
  TEST_ASSERT_TRUE(r.report.current_high);
  TEST_ASSERT_TRUE(r.report.fanFailure());
  TEST_ASSERT_FALSE(r.report.feedback_decided);
  TEST_ASSERT_FALSE(r.on_at_the_end);
  // The fan was on for the settling time and two samples, not for 8 s.
  TEST_ASSERT_LESS_THAN_UINT32(1000, r.on_ms);
}

void test_the_offset_of_the_monitor_is_taken_off(void)
{
  Bench bench;
  bench.offset_a = 0.02f;  // a monitor that reads 20 mA with nothing on
  bench.fan_a    = 0.02f;  // a "fan" that draws less than the minimum
  bench.has_tach = false;
  const Run r = runTest(bench, storedSetup());
  // 0.04 A read, 0.02 A of it offset: below 0.03 A, so no fan.
  TEST_ASSERT_TRUE(r.report.current_low);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.02f, r.report.amps);
}

void test_slow_fan_with_tachometer_declares_the_failure_and_skips_the_loop(void)
{
  Bench bench;
  bench.rpm_per_duty = 2000.0 / 130.0;
  const Run r = runTest(bench, storedSetup());
  TEST_ASSERT_TRUE(r.report.feedback_decided);
  TEST_ASSERT_TRUE(r.report.has_feedback);
  TEST_ASSERT_TRUE(r.report.rpm_low);
  TEST_ASSERT_TRUE(r.report.fanFailure());
  TEST_ASSERT_FALSE(r.report.loop_checked);
  TEST_ASSERT_EQUAL_UINT32(130, r.max_ctl);
}

void test_loop_disabled_is_not_checked(void)
{
  Bench bench;
  const Run r = runTest(bench, storedSetup(false));
  TEST_ASSERT_TRUE(r.report.has_feedback);
  TEST_ASSERT_FALSE(r.report.fanFailure());
  TEST_ASSERT_FALSE(r.report.loop_checked);
  TEST_ASSERT_FALSE(r.report.outlet_blocked);
  TEST_ASSERT_EQUAL_UINT32(130, r.max_ctl);
}

void test_blocked_outlet_shows_as_too_much_duty(void)
{
  // Enough speed at the stored duty to pass step 3, but the loop cannot hold
  // its 4000 rpm without going past the limit.
  Bench bench;
  bench.rpm_per_duty = 3100.0 / 130.0;
  FanSetup setup     = storedSetup();
  // A stiffer plant than a real fan would need minutes with these tunings;
  // what is checked here is the verdict, so the loop starts close to it.
  setup.ctl_pwm      = 215;
  bench.rpm_per_duty = 3100.0 / 215.0;
  const Run r = runTest(bench, setup);
  TEST_ASSERT_TRUE(r.report.has_feedback);
  TEST_ASSERT_FALSE(r.report.rpm_low);
  TEST_ASSERT_TRUE(r.report.loop_checked);
  TEST_ASSERT_TRUE(r.report.loop_duty > kFanTestBlockedDuty);
  TEST_ASSERT_TRUE(r.report.outlet_blocked);
  TEST_ASSERT_FALSE(r.report.fanFailure());
  TEST_ASSERT_FALSE(r.on_at_the_end);
}

void test_no_current_monitor_declares_the_failure_without_powering_the_fan(void)
{
  Bench bench;
  bench.monitor = false;
  const Run r = runTest(bench, storedSetup());
  TEST_ASSERT_TRUE(r.report.done);
  TEST_ASSERT_TRUE(r.report.no_monitor);
  TEST_ASSERT_TRUE(r.report.fanFailure());
  TEST_ASSERT_FALSE(r.report.feedback_decided);
  TEST_ASSERT_EQUAL_UINT32(0, r.on_ms);
  TEST_ASSERT_UINT32_WITHIN(50, kFanTestOffsetMaxMs, r.took_ms);
}

void test_a_sample_older_than_the_test_is_not_used(void)
{
  // The monitor answered once, long ago, with a current that would pass; no
  // sample arrives during the test.
  FanSelfTest test;
  test.start(storedSetup(), 1000);
  FanTestInputs in = {};
  in.amps_seq      = 77;
  in.amps          = 0.2f;
  FanTestDrive d   = {};
  for (uint32_t now = 1000; now < 6000 && test.running(); now += kTick) {
    d = test.update(in, now);
    TEST_ASSERT_EQUAL_UINT32(0, d.supply_duty);
  }
  TEST_ASSERT_TRUE(test.report().no_monitor);
}

void test_restart_gives_a_clean_report(void)
{
  Bench broken;
  broken.fan_a = 0.0f;
  FanSelfTest test;
  test.start(storedSetup(), 1000);
  FanTestDrive d = {};
  uint32_t now   = 1000;
  for (; test.running(); now += kTick) {
    d = test.update(broken.step(d, now), now);
  }
  TEST_ASSERT_TRUE(test.report().current_low);

  Bench good;
  good.seq = broken.seq;
  test.start(storedSetup(), now);
  d = FanTestDrive();
  for (; test.running(); now += kTick) {
    d = test.update(good.step(d, now), now);
  }
  TEST_ASSERT_TRUE(test.report().done);
  TEST_ASSERT_FALSE(test.report().fanFailure());
  TEST_ASSERT_TRUE(test.report().has_feedback);
}

void test_clock_wrap_during_the_test(void)
{
  Bench bench;
  const Run r = runTest(bench, storedSetup(), 0xFFFFF000u);
  TEST_ASSERT_TRUE(r.report.done);
  TEST_ASSERT_FALSE(r.report.fanFailure());
  TEST_ASSERT_TRUE(r.report.loop_checked);
}

// A current that is not a number is no reading: a failure, not a pass
// (review of PR #62, B-3).
void test_a_current_that_is_not_a_number_is_a_failure(void)
{
  Bench bench;
  bench.fan_a = NAN;
  const Run r = runTest(bench, storedSetup());
  TEST_ASSERT_TRUE(r.report.done);
  TEST_ASSERT_TRUE(r.report.no_monitor);
  TEST_ASSERT_TRUE(r.report.fanFailure());
  TEST_ASSERT_FALSE(r.report.feedback_decided);
  TEST_ASSERT_FALSE(r.on_at_the_end);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_idle_until_started);
  RUN_TEST(test_fan_with_tachometer_passes_and_checks_the_loop);
  RUN_TEST(test_no_speed_reading_is_a_fan_failure);
  RUN_TEST(test_no_fan_declares_the_failure_and_decides_nothing_about_the_tachometer);
  RUN_TEST(test_a_current_that_is_not_a_number_is_a_failure);
  RUN_TEST(test_current_just_inside_the_limits_passes);
  RUN_TEST(test_overcurrent_ends_at_the_second_reading);
  RUN_TEST(test_the_offset_of_the_monitor_is_taken_off);
  RUN_TEST(test_slow_fan_with_tachometer_declares_the_failure_and_skips_the_loop);
  RUN_TEST(test_loop_disabled_is_not_checked);
  RUN_TEST(test_blocked_outlet_shows_as_too_much_duty);
  RUN_TEST(test_no_current_monitor_declares_the_failure_without_powering_the_fan);
  RUN_TEST(test_a_sample_older_than_the_test_is_not_used);
  RUN_TEST(test_restart_gives_a_clean_report);
  RUN_TEST(test_clock_wrap_during_the_test);
  return UNITY_END();
}
