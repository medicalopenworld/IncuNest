// The start-up test of the heater (heater_selftest.h).
#include <cmath>
#include <unity.h>

#include "heater_selftest.h"

namespace {

constexpr uint32_t kTick     = 10;  // period of the control task
constexpr uint32_t kSampleMs = 200; // a new current sample 5 times a second

// The test with its clock and a heater that takes `amps_on` at full duty and
// `amps_off` at rest, read by a monitor that gives a sample every 200 ms.
struct Rig {
  HeaterSelfTest test;
  uint32_t t        = 5000;
  uint32_t seq      = 0;
  float amps_on     = 4.8f;
  float amps_off    = 0.02f;
  bool monitor      = true;
  bool stop         = false;
  uint32_t duty     = 0;
  uint32_t on_ticks = 0;

  void step(void)
  {
    if (monitor && (t % kSampleMs) == 0) {
      seq++;
    }
    HeaterTestInputs in = {};
    in.amps_seq         = seq;
    in.amps             = (duty != 0) ? amps_on : amps_off;
    in.stop             = stop;
    duty                = test.update(in, t);
    if (duty != 0) {
      on_ticks++;
    }
    t += kTick;
  }

  // Runs until the test ends, `max_ms` at most. Returns the time it took.
  uint32_t runToEnd(uint32_t max_ms = 20000)
  {
    const uint32_t from = t;
    while (test.running() && t - from < max_ms) {
      step();
    }
    return t - from;
  }
};

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_idle_until_started(void)
{
  Rig rig;
  rig.step();
  TEST_ASSERT_FALSE(rig.test.running());
  TEST_ASSERT_EQUAL_UINT32(0, rig.duty);
  TEST_ASSERT_FALSE(rig.test.report().done);
}

void test_a_good_heater_passes(void)
{
  Rig rig;
  rig.test.start(rig.t);
  TEST_ASSERT_TRUE(rig.test.running());
  rig.runToEnd();
  const HeaterTestReport &r = rig.test.report();
  TEST_ASSERT_TRUE(r.done);
  TEST_ASSERT_TRUE(r.passed());
  TEST_ASSERT_FALSE(r.heaterFault());
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 0.02f, r.offset_a);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 4.78f, r.amps);
  // Full power for the settling time and a 10-sample window, no more.
  TEST_ASSERT_TRUE(r.on_ms >= 2000 && r.on_ms <= 2500);
  TEST_ASSERT_EQUAL_UINT32(r.on_ms / kTick, rig.on_ticks);
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(0, rig.duty);
}

void test_the_heater_is_off_while_the_offset_is_measured(void)
{
  Rig rig;
  rig.test.start(rig.t);
  while (rig.test.phase() == HeaterTestPhase::Offset) {
    TEST_ASSERT_EQUAL_UINT32(0, rig.duty);
    rig.step();
  }
  TEST_ASSERT_EQUAL(HeaterTestPhase::Current, rig.test.phase());
  TEST_ASSERT_EQUAL_UINT32(kHeaterTestDuty, rig.duty);
}

void test_no_heater_is_a_fault_after_the_full_wait(void)
{
  Rig rig;
  rig.amps_on = 0.02f; // nothing changes when it is switched on
  rig.test.start(rig.t);
  rig.runToEnd();
  const HeaterTestReport &r = rig.test.report();
  TEST_ASSERT_TRUE(r.current_low);
  TEST_ASSERT_TRUE(r.heaterFault());
  TEST_ASSERT_FALSE(r.passed());
  TEST_ASSERT_UINT32_WITHIN(kTick, kHeaterTestCurrentMaxMs, r.on_ms);
}

void test_a_short_circuit_ends_the_test_in_well_under_a_second(void)
{
  Rig rig;
  rig.amps_on = 20.0f;
  rig.test.start(rig.t);
  rig.runToEnd();
  const HeaterTestReport &r = rig.test.report();
  TEST_ASSERT_TRUE(r.current_high);
  TEST_ASSERT_TRUE(r.heaterFault());
  TEST_ASSERT_TRUE(r.on_ms <= 700);
}

void test_no_monitor_never_switches_the_heater_on(void)
{
  Rig rig;
  rig.monitor = false;
  rig.test.start(rig.t);
  const uint32_t took       = rig.runToEnd();
  const HeaterTestReport &r = rig.test.report();
  TEST_ASSERT_TRUE(r.no_monitor);
  TEST_ASSERT_TRUE(r.heaterFault());
  TEST_ASSERT_UINT32_WITHIN(kTick, kHeaterTestOffsetMaxMs, took);
  TEST_ASSERT_EQUAL_UINT32(0, rig.on_ticks);
  TEST_ASSERT_EQUAL_UINT32(0, r.on_ms);
}

void test_monitor_lost_with_the_heater_on(void)
{
  Rig rig;
  rig.test.start(rig.t);
  while (rig.test.phase() == HeaterTestPhase::Offset) {
    rig.step();
  }
  rig.monitor = false;
  rig.runToEnd();
  const HeaterTestReport &r = rig.test.report();
  TEST_ASSERT_TRUE(r.no_monitor);
  TEST_ASSERT_UINT32_WITHIN(kTick, kHeaterTestCurrentMaxMs, r.on_ms);
}

void test_stop_ends_at_once_and_declares_nothing(void)
{
  Rig rig;
  rig.test.start(rig.t);
  while (rig.test.phase() == HeaterTestPhase::Offset) {
    rig.step();
  }
  for (int i = 0; i < 50; ++i) {
    rig.step();
  }
  TEST_ASSERT_EQUAL_UINT32(kHeaterTestDuty, rig.duty);
  rig.stop = true;
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(0, rig.duty);
  const HeaterTestReport &r = rig.test.report();
  TEST_ASSERT_TRUE(r.done);
  TEST_ASSERT_TRUE(r.stopped);
  TEST_ASSERT_FALSE(r.heaterFault());
  TEST_ASSERT_FALSE(r.passed());
}

void test_stop_before_the_heater_was_switched_on(void)
{
  Rig rig;
  rig.stop = true;
  rig.test.start(rig.t);
  rig.step();
  TEST_ASSERT_FALSE(rig.test.running());
  TEST_ASSERT_TRUE(rig.test.report().stopped);
  TEST_ASSERT_EQUAL_UINT32(0, rig.on_ticks);
}

void test_limits_are_inclusive(void)
{
  {
    Rig rig;
    rig.amps_off = 0.0f;
    rig.amps_on  = kHeaterTestMinA;
    rig.test.start(rig.t);
    rig.runToEnd();
    TEST_ASSERT_TRUE(rig.test.report().passed());
  }
  {
    Rig rig;
    rig.amps_off = 0.0f;
    rig.amps_on  = kHeaterTestMaxA;
    rig.test.start(rig.t);
    rig.runToEnd();
    TEST_ASSERT_TRUE(rig.test.report().passed());
  }
}

void test_the_offset_is_taken_away(void)
{
  Rig rig;
  rig.amps_off = 1.0f; // something else on the same monitor
  rig.amps_on  = 2.2f; // 1.2 A of heater: below the minimum
  rig.test.start(rig.t);
  rig.runToEnd();
  TEST_ASSERT_TRUE(rig.test.report().current_low);
}

void test_it_can_be_run_again(void)
{
  Rig rig;
  rig.amps_on = 0.0f;
  rig.test.start(rig.t);
  rig.runToEnd();
  TEST_ASSERT_TRUE(rig.test.report().heaterFault());
  rig.amps_on  = 4.8f;
  rig.on_ticks = 0;
  rig.test.start(rig.t);
  TEST_ASSERT_FALSE(rig.test.report().done);
  rig.runToEnd();
  TEST_ASSERT_TRUE(rig.test.report().passed());
}

void test_clock_wrap(void)
{
  Rig rig;
  rig.t = 0xFFFFFFFFu - 1000u + 1u; // a multiple of 10 just before the wrap
  rig.test.start(rig.t);
  rig.runToEnd();
  TEST_ASSERT_TRUE(rig.test.report().passed());
}

// A current that is not a number passed every comparison as false: the test
// "passed" after the full wait at full power (review of PR #62, B-3).
void test_a_current_that_is_not_a_number_is_a_fault_at_once(void)
{
  Rig rig;
  rig.amps_on = NAN;
  rig.test.start(rig.t);
  rig.runToEnd();
  const HeaterTestReport &r = rig.test.report();
  TEST_ASSERT_TRUE(r.done);
  TEST_ASSERT_FALSE(r.passed());
  TEST_ASSERT_TRUE(r.no_monitor);
  TEST_ASSERT_TRUE(r.heaterFault());
  // At the first sample after the settling time, not after the full wait.
  TEST_ASSERT_TRUE(r.on_ms <= kHeaterTestSettleMs + 300);
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(0, rig.duty);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_idle_until_started);
  RUN_TEST(test_a_good_heater_passes);
  RUN_TEST(test_a_current_that_is_not_a_number_is_a_fault_at_once);
  RUN_TEST(test_the_heater_is_off_while_the_offset_is_measured);
  RUN_TEST(test_no_heater_is_a_fault_after_the_full_wait);
  RUN_TEST(test_a_short_circuit_ends_the_test_in_well_under_a_second);
  RUN_TEST(test_no_monitor_never_switches_the_heater_on);
  RUN_TEST(test_monitor_lost_with_the_heater_on);
  RUN_TEST(test_stop_ends_at_once_and_declares_nothing);
  RUN_TEST(test_stop_before_the_heater_was_switched_on);
  RUN_TEST(test_limits_are_inclusive);
  RUN_TEST(test_the_offset_is_taken_away);
  RUN_TEST(test_it_can_be_run_again);
  RUN_TEST(test_clock_wrap);
  return UNITY_END();
}
