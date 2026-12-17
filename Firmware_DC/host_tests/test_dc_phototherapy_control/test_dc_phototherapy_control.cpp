// The phototherapy lamp as pure logic (phototherapy_control.h).
#include <cmath>

#include <unity.h>

#include "phototherapy_control.h"

namespace {

constexpr uint32_t kTick    = 10;    // period of the control task
constexpr uint32_t kT0      = 10000; // the control never starts at time 0
constexpr uint32_t kReadMs  = 110;   // a new reading of the current (CURRENT_UPDATE_PERIOD_MS)
constexpr float kGainNormal = 0.45f / 130.0f; // a lamp that takes the target at PWM 130

// The control with a lamp behind it: the current follows the PWM written.
struct Rig {
  PhototherapyControl photo;
  PhototherapyInputs in = {};
  PhototherapyOutputs out = {};
  uint32_t t         = kT0;
  uint32_t last_read = kT0;
  float gain         = kGainNormal; // amperes per count of PWM
  bool frozen        = false;       // the monitor answers, with the same reading
  bool nan_reading   = false;
  int seeds_saved    = 0;
  uint8_t last_seed  = 0;

  Rig()
  {
    in.ordered_on        = false;
    in.must_cut          = false;
    in.may_run           = true;
    in.current_a         = 0.0f;
    in.sample_seq        = 0;
    in.monitor_answering = true;
  }

  void step(void)
  {
    if (static_cast<uint32_t>(t - last_read) >= kReadMs) {
      last_read = t;
      if (in.monitor_answering && !frozen) {
        in.current_a = nan_reading ? NAN : gain * static_cast<float>(out.duty);
        in.sample_seq++;
      }
    }
    out = photo.update(in, t);
    if (out.save_seed) {
      seeds_saved++;
      last_seed = out.intensity;
    }
    t += kTick;
  }

  void run(uint32_t ms)
  {
    for (const uint32_t end = t + ms; t != end;) {
      step();
    }
  }

  // Milliseconds until the fault shows, looking for `limit_ms` at most.
  uint32_t timeToFault(uint32_t limit_ms)
  {
    const uint32_t from = t;
    for (const uint32_t end = t + limit_ms; t != end;) {
      step();
      if (out.fault) {
        return t - from;
      }
    }
    return limit_ms;
  }
};

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_off_is_off(void)
{
  Rig rig;
  rig.run(20000);
  TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
  TEST_ASSERT_FALSE(rig.out.lit);
  TEST_ASSERT_FALSE(rig.out.fault);
  TEST_ASSERT_FALSE(rig.out.cut);
  TEST_ASSERT_EQUAL_INT(0, rig.seeds_saved);
}

void test_the_first_session_starts_at_40_percent_and_holds_for_3_s(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.step();
  TEST_ASSERT_TRUE(rig.out.lit);
  TEST_ASSERT_TRUE(rig.out.settling);
  TEST_ASSERT_EQUAL_UINT32(kPhotoInitialPwm, rig.out.duty);
  rig.run(kPhotoSettleMs - kTick); // far from the target all the time
  TEST_ASSERT_EQUAL_UINT32(kPhotoInitialPwm, rig.out.duty);
  TEST_ASSERT_FALSE(rig.out.fault);
}

void test_it_climbs_one_count_a_second(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.run(kPhotoSettleMs + 10000);
  TEST_ASSERT_UINT32_WITHIN(1, kPhotoInitialPwm + 10u, rig.out.duty);
  TEST_ASSERT_FALSE(rig.out.settling);
}

void test_it_reaches_the_target_and_stays(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.run(60000);
  TEST_ASSERT_FLOAT_WITHIN(kPhotoToleranceA, kPhotoTargetA, rig.in.current_a);
  const uint32_t settled = rig.out.duty;
  rig.run(60000);
  TEST_ASSERT_EQUAL_UINT32(settled, rig.out.duty);
  TEST_ASSERT_FALSE(rig.out.fault);
}

void test_too_much_current_comes_down_fast(void)
{
  Rig rig;
  rig.photo.setStoredSeed(200); // 0.69 A with this lamp
  rig.in.ordered_on = true;
  rig.run(kPhotoSettleMs);
  TEST_ASSERT_EQUAL_UINT32(200, rig.out.duty);
  rig.run(500); // the first cycle above the target: one count
  TEST_ASSERT_EQUAL_UINT32(199, rig.out.duty);
  rig.run(1000); // from the second in a row, up to 20 counts a second
  TEST_ASSERT_EQUAL_UINT32(179, rig.out.duty);
  rig.run(5000);
  TEST_ASSERT_FLOAT_WITHIN(kPhotoToleranceA, kPhotoTargetA, rig.in.current_a);
}

void test_the_stored_seed_is_the_first_pwm(void)
{
  Rig rig;
  rig.photo.setStoredSeed(140);
  rig.in.ordered_on = true;
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(140, rig.out.duty);
}

void test_a_seed_that_arrives_with_the_lamp_lit_is_ignored(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.step();
  rig.photo.setStoredSeed(250);
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(kPhotoInitialPwm, rig.out.duty);
}

void test_the_next_session_starts_where_the_last_one_ended(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.run(60000);
  const uint32_t settled = rig.out.duty;
  TEST_ASSERT_NOT_EQUAL(kPhotoInitialPwm, settled);
  rig.in.ordered_on = false;
  rig.run(5000);
  TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
  rig.in.ordered_on = true;
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(settled, rig.out.duty);
  TEST_ASSERT_TRUE(rig.out.settling);
}

void test_it_never_goes_below_the_minimum_pwm(void)
{
  Rig rig;
  rig.gain = 0.2f; // far too much current at any PWM
  rig.in.ordered_on = true;
  rig.run(60000);
  TEST_ASSERT_EQUAL_UINT32(kPhotoMinPwm, rig.out.duty);
}

void test_a_weak_lamp_takes_the_pwm_to_the_top_slowly(void)
{
  Rig rig;
  rig.gain = 0.30f / 255.0f; // 0.30 A at the full PWM: the target is out of reach
  rig.in.ordered_on = true;
  rig.run(kPhotoSettleMs + 100000);
  TEST_ASSERT_TRUE(rig.out.duty <= kPhotoInitialPwm + 101u);
  rig.run(100000);
  TEST_ASSERT_EQUAL_UINT32(kPhotoMaxPwm, rig.out.duty);
  TEST_ASSERT_FALSE(rig.out.fault);
  TEST_ASSERT_EQUAL_INT(0, rig.seeds_saved);
}

void test_an_unplugged_lamp_is_a_fault_and_the_pwm_does_not_move(void)
{
  Rig rig;
  rig.gain = 0.0f;
  rig.in.ordered_on = true;
  const uint32_t ms = rig.timeToFault(20000);
  // 3 s of settling and 5 cycles of 1 s.
  TEST_ASSERT_TRUE(ms >= 7000);
  TEST_ASSERT_TRUE(ms <= 9500);
  rig.run(60000);
  TEST_ASSERT_TRUE(rig.out.fault);
  TEST_ASSERT_TRUE(rig.out.lit); // the alarm stops nothing
  TEST_ASSERT_EQUAL_UINT32(kPhotoInitialPwm, rig.out.duty);
}

void test_a_bad_contact_is_a_fault_and_the_pwm_does_not_climb(void)
{
  Rig rig;
  rig.gain = 0.02f / static_cast<float>(kPhotoInitialPwm); // 0.02 A: above 0, below 0.05 A
  rig.in.ordered_on = true;
  rig.run(120000);
  TEST_ASSERT_TRUE(rig.out.fault);
  TEST_ASSERT_EQUAL_UINT32(kPhotoInitialPwm, rig.out.duty);
}

void test_the_fault_goes_at_0_08_a_and_not_before(void)
{
  Rig rig;
  rig.gain = 0.0f;
  rig.in.ordered_on = true;
  rig.run(15000);
  TEST_ASSERT_TRUE(rig.out.fault);
  rig.gain = 0.06f / static_cast<float>(rig.out.duty);
  rig.run(1500);
  TEST_ASSERT_TRUE(rig.out.fault);
  // The loop climbs meanwhile: the reading is kept at 0.09 A by hand.
  rig.frozen            = true;
  rig.in.current_a      = 0.09f;
  for (int i = 0; i < 300 && rig.out.fault; ++i) {
    rig.in.sample_seq++;
    rig.step();
  }
  TEST_ASSERT_FALSE(rig.out.fault);
}

void test_the_fault_goes_when_the_lamp_is_switched_off(void)
{
  Rig rig;
  rig.gain = 0.0f;
  rig.in.ordered_on = true;
  rig.run(15000);
  TEST_ASSERT_TRUE(rig.out.fault);
  rig.in.ordered_on = false;
  rig.step();
  TEST_ASSERT_FALSE(rig.out.fault);
  TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
}

void test_a_frozen_reading_moves_nothing_and_is_a_fault(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.run(1000);
  rig.frozen = true; // 0.35 A for ever: below the target
  const uint32_t ms = rig.timeToFault(20000);
  TEST_ASSERT_TRUE(ms >= 6000);
  TEST_ASSERT_TRUE(ms <= 9500);
  // One step at most, on the last reading that was new.
  TEST_ASSERT_TRUE(rig.out.duty <= kPhotoInitialPwm + 1u);
  rig.run(60000);
  TEST_ASSERT_TRUE(rig.out.duty <= kPhotoInitialPwm + 1u);
}

void test_a_monitor_that_stops_answering_is_a_fault_until_it_comes_back(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.run(30000);
  const uint32_t before = rig.out.duty;
  TEST_ASSERT_FALSE(rig.out.fault);
  rig.in.monitor_answering = false;
  const uint32_t ms = rig.timeToFault(20000);
  TEST_ASSERT_TRUE(ms >= 4000);
  TEST_ASSERT_TRUE(ms <= 6500);
  TEST_ASSERT_EQUAL_UINT32(before, rig.out.duty);
  rig.in.monitor_answering = true;
  rig.run(2500);
  TEST_ASSERT_FALSE(rig.out.fault);
}

void test_what_is_not_a_number_is_no_reading(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.nan_reading   = true;
  const uint32_t ms = rig.timeToFault(20000);
  TEST_ASSERT_TRUE(ms >= 7000);
  TEST_ASSERT_TRUE(ms <= 9500);
  TEST_ASSERT_EQUAL_UINT32(kPhotoInitialPwm, rig.out.duty);
}

void test_an_alarm_cut_switches_it_off_and_it_settles_again(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.run(30000);
  const uint32_t before = rig.out.duty;
  rig.in.must_cut = true;
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
  TEST_ASSERT_FALSE(rig.out.lit);
  TEST_ASSERT_TRUE(rig.out.cut);
  rig.run(30000); // no current, on purpose: not a fault
  TEST_ASSERT_FALSE(rig.out.fault);
  TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
  rig.in.must_cut = false;
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(before, rig.out.duty);
  TEST_ASSERT_TRUE(rig.out.settling);
  TEST_ASSERT_FALSE(rig.out.cut);
  rig.run(kPhotoSettleMs - kTick);
  TEST_ASSERT_EQUAL_UINT32(before, rig.out.duty);
  TEST_ASSERT_FALSE(rig.out.fault);
}

void test_an_output_that_cannot_run_is_off_and_no_fault(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.in.may_run    = false;
  rig.run(30000);
  TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
  TEST_ASSERT_FALSE(rig.out.lit);
  TEST_ASSERT_FALSE(rig.out.cut);
  TEST_ASSERT_FALSE(rig.out.fault);
  rig.in.may_run = true;
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(kPhotoInitialPwm, rig.out.duty);
  TEST_ASSERT_TRUE(rig.out.settling);
}

void test_the_seed_is_stored_once_inside_the_band(void)
{
  Rig rig;
  rig.gain = kPhotoTargetA / static_cast<float>(kPhotoInitialPwm); // on target at 40 %
  rig.in.ordered_on = true;
  rig.run(kPhotoSettleMs);
  TEST_ASSERT_EQUAL_INT(0, rig.seeds_saved);
  rig.run(2000);
  TEST_ASSERT_EQUAL_INT(1, rig.seeds_saved);
  TEST_ASSERT_EQUAL_UINT8(kPhotoInitialPwm, rig.last_seed);
  rig.run(300000);
  TEST_ASSERT_EQUAL_INT(1, rig.seeds_saved);
}

void test_a_new_seed_waits_a_minute(void)
{
  Rig rig;
  rig.gain = kPhotoTargetA / static_cast<float>(kPhotoInitialPwm);
  rig.in.ordered_on = true;
  rig.run(kPhotoSettleMs + 2000);
  TEST_ASSERT_EQUAL_INT(1, rig.seeds_saved);
  rig.gain = kPhotoTargetA / 110.0f; // the lamp changes: on target at PWM 110
  rig.run(30000);                    // on target again, inside the minute
  TEST_ASSERT_FLOAT_WITHIN(kPhotoToleranceA, kPhotoTargetA, rig.in.current_a);
  TEST_ASSERT_EQUAL_INT(1, rig.seeds_saved);
  rig.run(40000);
  TEST_ASSERT_EQUAL_INT(2, rig.seeds_saved);
  TEST_ASSERT_EQUAL_UINT8(static_cast<uint8_t>(rig.out.duty), rig.last_seed);
}

void test_a_stored_seed_that_still_holds_is_not_stored_again(void)
{
  Rig rig;
  rig.photo.setStoredSeed(130);
  rig.in.ordered_on = true;
  rig.run(300000);
  TEST_ASSERT_EQUAL_UINT32(130, rig.out.duty);
  TEST_ASSERT_EQUAL_INT(0, rig.seeds_saved);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_off_is_off);
  RUN_TEST(test_the_first_session_starts_at_40_percent_and_holds_for_3_s);
  RUN_TEST(test_it_climbs_one_count_a_second);
  RUN_TEST(test_it_reaches_the_target_and_stays);
  RUN_TEST(test_too_much_current_comes_down_fast);
  RUN_TEST(test_the_stored_seed_is_the_first_pwm);
  RUN_TEST(test_a_seed_that_arrives_with_the_lamp_lit_is_ignored);
  RUN_TEST(test_the_next_session_starts_where_the_last_one_ended);
  RUN_TEST(test_it_never_goes_below_the_minimum_pwm);
  RUN_TEST(test_a_weak_lamp_takes_the_pwm_to_the_top_slowly);
  RUN_TEST(test_an_unplugged_lamp_is_a_fault_and_the_pwm_does_not_move);
  RUN_TEST(test_a_bad_contact_is_a_fault_and_the_pwm_does_not_climb);
  RUN_TEST(test_the_fault_goes_at_0_08_a_and_not_before);
  RUN_TEST(test_the_fault_goes_when_the_lamp_is_switched_off);
  RUN_TEST(test_a_frozen_reading_moves_nothing_and_is_a_fault);
  RUN_TEST(test_a_monitor_that_stops_answering_is_a_fault_until_it_comes_back);
  RUN_TEST(test_what_is_not_a_number_is_no_reading);
  RUN_TEST(test_an_alarm_cut_switches_it_off_and_it_settles_again);
  RUN_TEST(test_an_output_that_cannot_run_is_off_and_no_fault);
  RUN_TEST(test_the_seed_is_stored_once_inside_the_band);
  RUN_TEST(test_a_new_seed_waits_a_minute);
  RUN_TEST(test_a_stored_seed_that_still_holds_is_not_stored_again);
  return UNITY_END();
}