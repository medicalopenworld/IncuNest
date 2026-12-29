// The heater as pure logic (heater_control.h).
#include <cmath>

#include <unity.h>

#include "heater_control.h"

namespace {

constexpr uint32_t kTick     = 10;    // period of the control task
constexpr uint32_t kSampleMs = 200;   // a new current sample 5 times a second
constexpr uint32_t kT0       = 10000; // the control never starts before the first 4 s

// The heater control with its clock and a current monitor that gives a new
// sample every 200 ms (while `monitor` is true).
struct Rig {
  HeaterControl heater;
  HeaterInputs in = {};
  uint32_t t      = kT0;
  bool monitor    = true;

  Rig()
  {
    in.control_on = false;
    in.air_mode   = true;
    in.setpoint_c = 36.0;
    in.air_c      = 25.0;
    in.skin_c     = 30.0;
    in.must_cut   = false;
    in.current_a  = 2.0f;
    in.max_amps   = 9.5f;
    in.supply_cap = 255;
  }

  HeaterOutputs step(void)
  {
    if (monitor && (t % kSampleMs) == 0) {
      in.current_seq++;
    }
    const HeaterOutputs out = heater.update(in, t);
    t += kTick;
    return out;
  }

  // Runs for `ms`; returns the last outputs.
  HeaterOutputs run(uint32_t ms)
  {
    HeaterOutputs out = {};
    for (const uint32_t end = t + ms; t != end;) {
      out = step();
    }
    return out;
  }
};

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_control_off_writes_nothing(void)
{
  Rig rig;
  const HeaterOutputs out = rig.run(60000);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
  TEST_ASSERT_FALSE(out.regulating);
  TEST_ASSERT_FALSE(out.air_loop);
  TEST_ASSERT_FALSE(out.skin_loop);
  TEST_ASSERT_EQUAL_INT(kHeaterPwmMax, out.ramp_max); // at rest the top is the maximum
}

void test_start_comes_in_at_duty_one(void)
{
  Rig rig;
  rig.run(1000);
  rig.in.control_on       = true;
  const HeaterOutputs out = rig.step();
  TEST_ASSERT_TRUE(out.regulating);
  TEST_ASSERT_TRUE(out.air_loop);
  TEST_ASSERT_FALSE(out.skin_loop);
  TEST_ASSERT_EQUAL_INT(kHeaterStartPwm, out.ramp_max);
  // 11 degC below the set point: the loop asks for everything, the ramp gives 1.
  TEST_ASSERT_EQUAL_UINT32(1, out.duty);
}

void test_skin_mode_starts_the_skin_loop(void)
{
  Rig rig;
  rig.in.air_mode         = false;
  rig.in.control_on       = true;
  const HeaterOutputs out = rig.step();
  TEST_ASSERT_TRUE(out.skin_loop);
  TEST_ASSERT_FALSE(out.air_loop);
  TEST_ASSERT_EQUAL_UINT32(1, out.duty);
}

void test_ramp_climbs_three_counts_every_three_samples(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.step(); // starts at kT0, which is also a sample: 1 of 3
  // Two more samples (at +200 and +400 ms) complete the first three.
  HeaterOutputs out = rig.run(390);
  TEST_ASSERT_EQUAL_INT(1, out.ramp_max);
  out = rig.run(10);
  TEST_ASSERT_EQUAL_INT(4, out.ramp_max);
  out = rig.run(600);
  TEST_ASSERT_EQUAL_INT(7, out.ramp_max);
  // The duty only follows when the loop computes again, 4 s after the start.
  TEST_ASSERT_EQUAL_UINT32(1, out.duty);
  out = rig.run(4000 - 1010);
  TEST_ASSERT_EQUAL_UINT32(1, out.duty);
  out = rig.step(); // kT0 + 4000: 21 samples, 7 steps
  TEST_ASSERT_EQUAL_INT(22, out.ramp_max);
  TEST_ASSERT_EQUAL_UINT32(22, out.duty);
}

void test_ramp_reaches_full_power_in_under_a_minute(void)
{
  Rig rig;
  rig.in.control_on = true;
  HeaterOutputs out = rig.run(48000);
  TEST_ASSERT_TRUE(out.duty < 255);
  out = rig.run(8000);
  TEST_ASSERT_EQUAL_INT(255, out.ramp_max);
  TEST_ASSERT_EQUAL_UINT32(255, out.duty);
  TEST_ASSERT_FALSE(out.capped);
}

void test_without_current_samples_the_ramp_stays_parked(void)
{
  Rig rig;
  rig.monitor       = false;
  rig.in.control_on = true;
  const HeaterOutputs out = rig.run(120000);
  TEST_ASSERT_EQUAL_INT(kHeaterStartPwm, out.ramp_max);
  TEST_ASSERT_EQUAL_UINT32(1, out.duty);
}

void test_supply_cap_clips_the_duty_not_the_loop(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.in.supply_cap = 102; // battery: 40 %
  const HeaterOutputs out = rig.run(60000);
  TEST_ASSERT_EQUAL_UINT32(102, out.duty);
  TEST_ASSERT_TRUE(out.capped);
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 255.0, out.pid_output);
}

void test_over_the_current_limit_the_ramp_comes_down(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.run(60000);
  rig.in.current_a  = 10.0f; // over 9.5 A
  HeaterOutputs out = rig.run(600);
  TEST_ASSERT_EQUAL_INT(252, out.ramp_max);
  // Between the limit less the margin and the limit: it holds.
  rig.in.current_a = 9.0f;
  out              = rig.run(6000);
  TEST_ASSERT_EQUAL_INT(252, out.ramp_max);
  TEST_ASSERT_EQUAL_UINT32(252, out.duty);
  // Under the margin: up again.
  rig.in.current_a = 8.0f;
  out              = rig.run(600);
  TEST_ASSERT_EQUAL_INT(255, out.ramp_max);
}

void test_a_lasting_overcurrent_leaves_almost_nothing(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.run(60000);
  rig.in.current_a        = 12.0f;
  const HeaterOutputs out = rig.run(120000);
  TEST_ASSERT_EQUAL_INT(0, out.ramp_max); // never below zero
  // A top of 0 is not a valid pair of limits for the regulator (0..0), so the
  // last valid one, 0..3, stays: about 1 % of duty.
  TEST_ASSERT_TRUE(out.duty <= 3);
}

void test_alarm_cut_writes_zero_and_the_heater_comes_back_from_one(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.run(60000);
  rig.in.must_cut   = true;
  HeaterOutputs out = rig.step();
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
  TEST_ASSERT_TRUE(out.cut);
  TEST_ASSERT_TRUE(out.regulating); // the loops keep running under the cut
  out = rig.run(20000);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
  TEST_ASSERT_EQUAL_INT(255, out.ramp_max);

  rig.in.must_cut = false;
  out             = rig.step();
  TEST_ASSERT_FALSE(out.cut);
  TEST_ASSERT_EQUAL_INT(kHeaterStartPwm, out.ramp_max);
  TEST_ASSERT_EQUAL_UINT32(1, out.duty);
  out = rig.run(60000);
  TEST_ASSERT_EQUAL_UINT32(255, out.duty);
}

void test_control_off_stops_at_once_and_a_new_start_ramps_again(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.run(60000);
  rig.in.control_on = false;
  HeaterOutputs out = rig.step();
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
  TEST_ASSERT_FALSE(out.regulating);
  // PRB-58: the loop output keeps its last value while stopped.
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 255.0, out.pid_output);
  out = rig.run(5000);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);

  rig.in.control_on = true;
  out               = rig.step();
  TEST_ASSERT_EQUAL_INT(kHeaterStartPwm, out.ramp_max);
  TEST_ASSERT_EQUAL_UINT32(1, out.duty); // the stale 255 is clipped by the ramp
}

void test_starting_under_a_cut_writes_nothing(void)
{
  Rig rig;
  rig.in.must_cut   = true;
  rig.in.control_on = true;
  const HeaterOutputs out = rig.run(30000);
  TEST_ASSERT_TRUE(out.regulating);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
}

// Brings the rig to full ramp with the temperature far below the set point,
// and stops half way between two computations of the loop.
void rampUpAndStopBetweenComputations(Rig &rig)
{
  rig.in.control_on = true;
  rig.run(60000 + 2000);
}

void test_air_loop_duty_is_truncated_and_its_integral_works_only_near_the_set_point(void)
{
  Rig rig;
  rampUpAndStopBetweenComputations(rig);
  // 0.5 degC below, inside the band: P = 75, and the integral adds
  // 0.75 x 4 s x 0.5 = 1.5 per computation.
  rig.in.air_c      = rig.in.setpoint_c - 0.5;
  HeaterOutputs out = rig.run(4000); // first one: the derivative term rules
  out               = rig.run(4000); // second one: 75 + 2 x 1.5
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 78.0, out.pid_output);
  out = rig.run(4000);
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 79.5, out.pid_output);
  TEST_ASSERT_EQUAL_UINT32(79, out.duty); // truncated, not rounded
  out = rig.run(7 * 4000);                // 10 computations inside: integral 15
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 90.0, out.pid_output);

  // 3 degC above, outside the band, for 5 computations: the air loop takes
  // the integral gain away, so what it had accumulated stays.
  rig.in.air_c = rig.in.setpoint_c + 3.0;
  out          = rig.run(5 * 4000);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);

  // On the set point: the output is the integral alone.
  rig.in.air_c = rig.in.setpoint_c;
  out          = rig.run(2 * 4000);
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 15.0, out.pid_output);
}

void test_skin_loop_integral_works_only_near_the_set_point(void)
{
  Rig rig;
  rig.in.air_mode = false;
  rig.in.skin_c   = 25.0;
  rampUpAndStopBetweenComputations(rig);
  // 0.5 degC below: P = 50, integral 0.5 x 4 s x 0.5 = 1 per computation.
  rig.in.skin_c     = rig.in.setpoint_c - 0.5;
  HeaterOutputs out = rig.run(10 * 4000);
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 60.0, out.pid_output);

  // 3 degC above, outside the band, for 5 computations: as the air loop
  // (finding PRB-56), the gain is taken away and what had built up stays. With
  // the gain left on, as in the current firmware, it would be worked down, 6
  // per computation, to zero.
  rig.in.skin_c = rig.in.setpoint_c + 3.0;
  out           = rig.run(5 * 4000);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
  rig.in.skin_c = rig.in.setpoint_c;
  out           = rig.run(2 * 4000);
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 10.0, out.pid_output);

  // Far below, outside the band: nothing builds up while the skin is cold.
  rig.in.skin_c = rig.in.setpoint_c - 3.0;
  rig.run(10 * 4000);
  rig.in.skin_c = rig.in.setpoint_c;
  out           = rig.run(2 * 4000);
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 10.0, out.pid_output);
}

void test_change_of_mode_leaves_one_loop_and_starts_it_softly(void)
{
  // PRB-54, decided 2026-12-14: one loop at a time.
  Rig rig;
  rig.in.control_on = true;
  rig.run(30000);
  TEST_ASSERT_TRUE(rig.run(10).ramp_max > kHeaterStartPwm);
  rig.in.air_mode   = false;
  HeaterOutputs out = rig.step();
  TEST_ASSERT_FALSE(out.air_loop);
  TEST_ASSERT_TRUE(out.skin_loop);
  TEST_ASSERT_TRUE(out.regulating);
  TEST_ASSERT_EQUAL_INT(kHeaterStartPwm, out.ramp_max); // as after switching on
  TEST_ASSERT_TRUE(out.duty <= static_cast<uint32_t>(kHeaterStartPwm));
  out = rig.run(20000);
  TEST_ASSERT_FALSE(out.air_loop);
  TEST_ASSERT_TRUE(out.skin_loop);

  rig.in.air_mode = true;
  out             = rig.step();
  TEST_ASSERT_TRUE(out.air_loop);
  TEST_ASSERT_FALSE(out.skin_loop);
  TEST_ASSERT_EQUAL_INT(kHeaterStartPwm, out.ramp_max);

  rig.in.control_on = false;
  out               = rig.step();
  TEST_ASSERT_FALSE(out.air_loop);
  TEST_ASSERT_FALSE(out.skin_loop);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
}

void test_after_a_change_of_mode_the_other_temperature_does_not_pull_the_heater(void)
{
  // What was seen on the bench with both loops running: in skin mode with the
  // skin far below its set point, the air loop left behind asked for nothing
  // as soon as the air was over that same set point, and the duty jumped
  // between the two every few seconds.
  Rig rig;
  rig.in.setpoint_c = 36.5;
  rig.in.skin_c     = 30.0;
  rig.in.control_on = true;
  rig.run(30000);
  rig.in.air_mode = false;
  rig.in.air_c    = 38.0; // over the set point: an air loop would ask for 0
  rig.run(120000);
  for (const uint32_t end = rig.t + 30000; rig.t != end;) {
    TEST_ASSERT_EQUAL_UINT32(255, rig.step().duty);
  }

  // And the other way round: air mode, the skin over the set point.
  rig.in.air_mode   = true;
  rig.in.setpoint_c = 34.0;
  rig.in.air_c      = 28.0;
  rig.in.skin_c     = 36.0;
  rig.run(120000);
  for (const uint32_t end = rig.t + 30000; rig.t != end;) {
    TEST_ASSERT_EQUAL_UINT32(255, rig.step().duty);
  }
}
void test_without_a_temperature_the_duty_is_zero_and_the_loop_is_not_poisoned(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.run(60000);
  rig.in.air_c      = NAN;
  HeaterOutputs out = rig.run(10000);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
  TEST_ASSERT_TRUE(out.no_reading);
  TEST_ASSERT_TRUE(out.regulating);
  TEST_ASSERT_TRUE(std::isfinite(out.pid_output));

  rig.in.air_c = 25.0;
  out          = rig.run(4000);
  TEST_ASSERT_FALSE(out.no_reading);
  TEST_ASSERT_EQUAL_UINT32(255, out.duty);
}

void test_in_air_mode_an_unplugged_skin_probe_does_not_stop_the_heater(void)
{
  // After a change from skin to air mode too: the skin loop is not running.
  Rig rig;
  rig.in.air_mode   = false;
  rig.in.control_on = true;
  rig.run(10000);
  rig.in.air_mode = true;
  rig.run(120000);
  rig.in.skin_c     = NAN;
  HeaterOutputs out = rig.run(10000);
  TEST_ASSERT_FALSE(out.skin_loop);
  TEST_ASSERT_FALSE(out.no_reading);
  TEST_ASSERT_EQUAL_UINT32(255, out.duty); // the air loop goes on heating
  TEST_ASSERT_TRUE(std::isfinite(out.pid_output));

  // The other way round it does: skin mode without skin probe. The air loop
  // stops and the skin loop waits for its first reading.
  rig.in.air_mode = false;
  out             = rig.run(100);
  TEST_ASSERT_FALSE(out.air_loop);
  TEST_ASSERT_FALSE(out.skin_loop);
  TEST_ASSERT_TRUE(out.no_reading);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
}

// Every output of `ms` of running: a number, and under the ramp and the cap.
static void assertSaneFor(Rig &rig, uint32_t ms)
{
  for (const uint32_t end = rig.t + ms; rig.t != end;) {
    const HeaterOutputs out = rig.step();
    TEST_ASSERT_TRUE(std::isfinite(out.pid_output));
    TEST_ASSERT_TRUE(out.duty <= static_cast<uint32_t>(out.ramp_max));
    TEST_ASSERT_TRUE(out.duty <= rig.in.supply_cap);
  }
}

void test_a_start_without_a_reading_waits_for_it_and_then_comes_in_at_duty_one(void)
{
  // Bench, 2026-12-14: the control resumed after a reset before the sensor had
  // read. The loop started on "not a number" and its first output reached the
  // pin as full duty for 4 s.
  Rig rig;
  rig.in.supply_cap = 102;
  rig.in.air_c      = NAN;
  rig.in.control_on = true;
  HeaterOutputs out = rig.run(5000);
  TEST_ASSERT_FALSE(out.air_loop);
  TEST_ASSERT_FALSE(out.regulating);
  TEST_ASSERT_TRUE(out.no_reading);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);

  rig.in.air_c = 24.3;
  out          = rig.step();
  TEST_ASSERT_TRUE(out.air_loop);
  TEST_ASSERT_FALSE(out.no_reading);
  TEST_ASSERT_EQUAL_INT(kHeaterStartPwm, out.ramp_max);
  assertSaneFor(rig, 120000);
  out = rig.run(10);
  TEST_ASSERT_EQUAL_UINT32(102, out.duty); // far from the set point: at the cap
}

void test_a_start_in_skin_mode_without_the_probe_waits_too(void)
{
  Rig rig;
  rig.in.air_mode   = false;
  rig.in.skin_c     = NAN;
  rig.in.control_on = true;
  HeaterOutputs out = rig.run(5000);
  TEST_ASSERT_FALSE(out.skin_loop);
  TEST_ASSERT_TRUE(out.no_reading);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);

  rig.in.skin_c = 30.0;
  assertSaneFor(rig, 60000);
  out = rig.run(10);
  TEST_ASSERT_TRUE(out.skin_loop);
  TEST_ASSERT_FALSE(out.no_reading);
}

void test_a_change_of_mode_without_the_new_reading_stops_the_heater_until_it_comes(void)
{
  // The change to air mode stops the skin loop. Without an air reading the
  // air loop does not start and nothing is heated.
  Rig rig;
  rig.in.air_mode   = false;
  rig.in.control_on = true;
  rig.run(30000);
  rig.in.air_mode   = true;
  rig.in.air_c      = NAN;
  HeaterOutputs out = rig.run(10000);
  TEST_ASSERT_FALSE(out.skin_loop);
  TEST_ASSERT_FALSE(out.air_loop);
  TEST_ASSERT_TRUE(out.no_reading);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);

  rig.in.air_c = 25.0;
  assertSaneFor(rig, 60000);
  out = rig.run(10);
  TEST_ASSERT_TRUE(out.air_loop);
  TEST_ASSERT_FALSE(out.no_reading);
}

void test_a_set_point_that_is_not_a_number_heats_nothing(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.in.setpoint_c = NAN;
  const HeaterOutputs out = rig.run(60000);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
  TEST_ASSERT_TRUE(out.no_reading);
}

void test_above_the_set_point_the_heater_is_off(void)
{
  Rig rig;
  rig.in.control_on = true;
  rig.in.air_c      = 37.0;
  const HeaterOutputs out = rig.run(60000);
  TEST_ASSERT_EQUAL_UINT32(0, out.duty);
  TEST_ASSERT_FALSE(out.cut);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_control_off_writes_nothing);
  RUN_TEST(test_start_comes_in_at_duty_one);
  RUN_TEST(test_skin_mode_starts_the_skin_loop);
  RUN_TEST(test_ramp_climbs_three_counts_every_three_samples);
  RUN_TEST(test_ramp_reaches_full_power_in_under_a_minute);
  RUN_TEST(test_without_current_samples_the_ramp_stays_parked);
  RUN_TEST(test_supply_cap_clips_the_duty_not_the_loop);
  RUN_TEST(test_over_the_current_limit_the_ramp_comes_down);
  RUN_TEST(test_a_lasting_overcurrent_leaves_almost_nothing);
  RUN_TEST(test_alarm_cut_writes_zero_and_the_heater_comes_back_from_one);
  RUN_TEST(test_control_off_stops_at_once_and_a_new_start_ramps_again);
  RUN_TEST(test_starting_under_a_cut_writes_nothing);
  RUN_TEST(test_air_loop_duty_is_truncated_and_its_integral_works_only_near_the_set_point);
  RUN_TEST(test_skin_loop_integral_works_only_near_the_set_point);
  RUN_TEST(test_change_of_mode_leaves_one_loop_and_starts_it_softly);
  RUN_TEST(test_after_a_change_of_mode_the_other_temperature_does_not_pull_the_heater);
  RUN_TEST(test_without_a_temperature_the_duty_is_zero_and_the_loop_is_not_poisoned);
  RUN_TEST(test_in_air_mode_an_unplugged_skin_probe_does_not_stop_the_heater);
  RUN_TEST(test_a_start_without_a_reading_waits_for_it_and_then_comes_in_at_duty_one);
  RUN_TEST(test_a_start_in_skin_mode_without_the_probe_waits_too);
  RUN_TEST(test_a_change_of_mode_without_the_new_reading_stops_the_heater_until_it_comes);
  RUN_TEST(test_a_set_point_that_is_not_a_number_heats_nothing);
  RUN_TEST(test_above_the_set_point_the_heater_is_off);
  return UNITY_END();
}
