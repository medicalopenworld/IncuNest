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
  int overs_saved    = 0;     // times the cut for too much current was sent to the store
  bool stored_over   = false; // what the store holds of it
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
    if (out.save_overcurrent) {
      overs_saved++;
      stored_over = out.overcurrent;
    }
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
  // Too much current for the loop at any PWM, and never enough to be
  // switched off (finding PRB-71): 1.2 A at the stored PWM, 0.6 A at the lowest.
  Rig rig;
  rig.gain = 0.06f;
  rig.photo.setStoredSeed(20);
  rig.in.ordered_on = true;
  rig.run(60000);
  TEST_ASSERT_EQUAL_UINT32(kPhotoMinPwm, rig.out.duty);
  TEST_ASSERT_FALSE(rig.out.overcurrent);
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

// --- too much current (finding PRB-71) --------------------------------------------

// A lamp that takes 2.5 A at the PWM it is switched on with.
constexpr float kGainShort = 2.5f / static_cast<float>(kPhotoInitialPwm);

void test_too_much_current_switches_the_lamp_off_and_keeps_it_off(void)
{
  Rig rig;
  rig.gain          = kGainShort;
  rig.in.ordered_on = true;
  uint32_t lit_ms   = 0;
  while (!rig.out.overcurrent && lit_ms < 5000) {
    rig.step();
    lit_ms += kTick;
  }
  // Three readings 110 ms apart, and not much more.
  TEST_ASSERT_TRUE(rig.out.overcurrent);
  TEST_ASSERT_UINT32_WITHIN(150, 3 * kReadMs + 60, lit_ms);
  TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
  TEST_ASSERT_FALSE(rig.out.lit);
  TEST_ASSERT_TRUE(rig.out.fault);
  TEST_ASSERT_TRUE(rig.photo.overcurrentAmps() > kPhotoOvercurrentA);
  // It does not come back by itself: an hour later it is still off.
  for (int i = 0; i < 360; ++i) {
    rig.run(10000);
    TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
    TEST_ASSERT_TRUE(rig.out.fault);
  }
  // Nor when an alarm cuts and lets go, nor when its output comes back.
  rig.in.must_cut = true;
  rig.run(2000);
  rig.in.must_cut = false;
  rig.in.may_run  = false;
  rig.run(2000);
  rig.in.may_run = true;
  rig.run(5000);
  TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
  TEST_ASSERT_TRUE(rig.out.overcurrent);
}

// Finding PRB-133: the cut is sent to the store when it is made and when it is
// lifted, and a restart that resumes the phototherapy keeps the lamp off.
void test_the_cut_for_too_much_current_outlives_a_restart(void)
{
  Rig before;
  before.gain = 2.5f / 250.0f;
  before.photo.setStoredSeed(250);
  before.in.ordered_on = true;
  before.run(2000);
  TEST_ASSERT_TRUE(before.out.overcurrent);
  TEST_ASSERT_EQUAL_INT(1, before.overs_saved);
  TEST_ASSERT_TRUE(before.stored_over);
  before.run(60000);
  TEST_ASSERT_EQUAL_INT(1, before.overs_saved); // stored once, not in every cycle

  // The restart: the seed of 250 is still what is stored, the phototherapy is
  // resumed. The lamp is now a good one, and it stays off all the same.
  Rig after;
  after.photo.setStoredSeed(250);
  after.photo.setStoredOvercurrent(before.stored_over);
  after.in.ordered_on = true;
  for (int i = 0; i < 60; ++i) {
    after.run(10000);
    TEST_ASSERT_EQUAL_UINT32(0, after.out.duty);
    TEST_ASSERT_TRUE(after.out.overcurrent);
    TEST_ASSERT_TRUE(after.out.fault);
  }
  TEST_ASSERT_EQUAL_INT(0, after.overs_saved); // nothing new to store

  // Ordered off: the cut is lifted, and the store is told.
  after.in.ordered_on = false;
  after.run(500);
  TEST_ASSERT_FALSE(after.out.overcurrent);
  TEST_ASSERT_FALSE(after.out.fault);
  TEST_ASSERT_EQUAL_INT(1, after.overs_saved);
  TEST_ASSERT_FALSE(after.stored_over);
  // The new try starts at the 40 % of a first session, not at the stored 250.
  after.in.ordered_on = true;
  after.step();
  TEST_ASSERT_EQUAL_UINT32(kPhotoInitialPwm, after.out.duty);
}

// A cold start, or a restart with the phototherapy off: the mark is dropped
// by the first cycle, and the lamp works when ordered.
void test_a_stored_cut_is_dropped_when_the_phototherapy_is_not_resumed(void)
{
  Rig rig;
  rig.photo.setStoredOvercurrent(true);
  rig.run(500);
  TEST_ASSERT_FALSE(rig.out.overcurrent);
  TEST_ASSERT_EQUAL_INT(1, rig.overs_saved);
  TEST_ASSERT_FALSE(rig.stored_over);
  rig.in.ordered_on = true;
  rig.run(10000);
  TEST_ASSERT_TRUE(rig.out.lit);
  TEST_ASSERT_FALSE(rig.out.fault);
}

// Nothing stored: nothing is written until there is a cut.
void test_no_cut_stored_means_no_write(void)
{
  Rig rig;
  rig.photo.setStoredOvercurrent(false);
  rig.in.ordered_on = true;
  rig.run(120000);
  rig.in.ordered_on = false;
  rig.run(1000);
  TEST_ASSERT_EQUAL_INT(0, rig.overs_saved);
}

void test_ordering_the_lamp_off_allows_a_new_try_no_higher_than_a_first_session(void)
{
  // A stored PWM of 250, with a lamp that takes 2.5 A there.
  Rig rig;
  rig.gain = 2.5f / 250.0f;
  rig.photo.setStoredSeed(250);
  rig.in.ordered_on = true;
  rig.run(2000);
  TEST_ASSERT_TRUE(rig.out.overcurrent);
  rig.in.ordered_on = false;
  rig.run(500);
  TEST_ASSERT_FALSE(rig.out.overcurrent);
  TEST_ASSERT_FALSE(rig.out.fault);
  // The fault is gone (a good lamp now). It starts at the 40 % of a first
  // session, never back at the PWM that was switched off, and regulates.
  rig.gain          = kGainNormal;
  rig.in.ordered_on = true;
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(kPhotoInitialPwm, rig.out.duty);
  rig.run(90000);
  TEST_ASSERT_FALSE(rig.out.overcurrent);
  TEST_ASSERT_FALSE(rig.out.fault);
  TEST_ASSERT_FLOAT_WITHIN(0.03f, kPhotoTargetA, rig.in.current_a);
}

void test_a_low_pwm_switched_off_is_not_raised_for_the_new_try(void)
{
  // 2.5 A at a stored PWM of 30: the new try is at 30 again, not at 40 %.
  Rig rig;
  rig.gain = 2.5f / 30.0f;
  rig.photo.setStoredSeed(30);
  rig.in.ordered_on = true;
  rig.run(2000);
  TEST_ASSERT_TRUE(rig.out.overcurrent);
  rig.in.ordered_on = false;
  rig.run(500);
  rig.gain          = 0.45f / 30.0f;
  rig.in.ordered_on = true;
  rig.step();
  TEST_ASSERT_EQUAL_UINT32(30, rig.out.duty);
}

void test_a_new_try_over_the_same_fault_is_switched_off_again(void)
{
  Rig rig;
  rig.gain          = kGainShort;
  rig.in.ordered_on = true;
  rig.run(2000);
  TEST_ASSERT_TRUE(rig.out.overcurrent);
  rig.in.ordered_on = false;
  rig.run(500);
  rig.in.ordered_on = true;
  rig.run(2000);
  TEST_ASSERT_TRUE(rig.out.overcurrent);
  TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
}

void test_the_working_current_and_its_peak_are_not_too_much(void)
{
  // 1.2 A at the PWM of the switch-on: the peak of our lamp. The loop brings
  // it down; nothing is switched off.
  Rig rig;
  rig.gain          = 1.2f / static_cast<float>(kPhotoInitialPwm);
  rig.in.ordered_on = true;
  rig.run(60000);
  TEST_ASSERT_FALSE(rig.out.overcurrent);
  TEST_ASSERT_FALSE(rig.out.fault);
  TEST_ASSERT_TRUE(rig.out.lit);
  TEST_ASSERT_FLOAT_WITHIN(0.03f, kPhotoTargetA, rig.in.current_a);
  // Just under the limit, for ever: not switched off either.
  Rig edge;
  edge.gain          = (kPhotoOvercurrentA - 0.01f) / static_cast<float>(kPhotoInitialPwm);
  edge.in.ordered_on = true;
  edge.run(600);
  TEST_ASSERT_FALSE(edge.out.overcurrent);
}

void test_one_reading_too_high_is_not_enough(void)
{
  Rig rig;
  rig.in.ordered_on = true;
  rig.run(20000);
  TEST_ASSERT_TRUE(rig.out.lit);
  // Two readings in a row above the limit, then a good one: nothing.
  for (int round = 0; round < 20; ++round) {
    for (int i = 0; i < 2; ++i) {
      rig.in.current_a = 3.0f;
      rig.in.sample_seq++;
      rig.out = rig.photo.update(rig.in, rig.t);
      rig.t += kTick;
    }
    rig.in.current_a = 0.45f;
    rig.in.sample_seq++;
    rig.out = rig.photo.update(rig.in, rig.t);
    rig.t += kTick;
    TEST_ASSERT_FALSE(rig.out.overcurrent);
  }
  // The same reading seen in many cycles counts once.
  rig.in.current_a = 3.0f;
  rig.in.sample_seq++;
  for (int i = 0; i < 500; ++i) {
    rig.out = rig.photo.update(rig.in, rig.t);
    rig.t += kTick;
  }
  TEST_ASSERT_FALSE(rig.out.overcurrent);
  // A reading that is not a number is no reading, and breaks the run.
  rig.in.current_a = NAN;
  rig.in.sample_seq++;
  rig.out = rig.photo.update(rig.in, rig.t);
  rig.t += kTick;
  for (int i = 0; i < 2; ++i) {
    rig.in.current_a = 3.0f;
    rig.in.sample_seq++;
    rig.out = rig.photo.update(rig.in, rig.t);
    rig.t += kTick;
  }
  TEST_ASSERT_FALSE(rig.out.overcurrent);
  // The third in a row is.
  rig.in.sample_seq++;
  rig.out = rig.photo.update(rig.in, rig.t);
  TEST_ASSERT_TRUE(rig.out.overcurrent);
  TEST_ASSERT_EQUAL_UINT32(0, rig.out.duty);
}

void test_a_lamp_that_is_off_is_never_too_much_current(void)
{
  // A reading left over, or made up by noise, with the lamp off or cut.
  Rig rig;
  rig.in.ordered_on = true;
  rig.in.must_cut   = true;
  for (int i = 0; i < 50; ++i) {
    rig.in.current_a = 3.0f;
    rig.in.sample_seq++;
    rig.out = rig.photo.update(rig.in, rig.t);
    rig.t += kTick;
  }
  TEST_ASSERT_FALSE(rig.out.overcurrent);
  TEST_ASSERT_FALSE(rig.out.fault);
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
  RUN_TEST(test_too_much_current_switches_the_lamp_off_and_keeps_it_off);
  RUN_TEST(test_ordering_the_lamp_off_allows_a_new_try_no_higher_than_a_first_session);
  RUN_TEST(test_a_low_pwm_switched_off_is_not_raised_for_the_new_try);
  RUN_TEST(test_a_new_try_over_the_same_fault_is_switched_off_again);
  RUN_TEST(test_the_working_current_and_its_peak_are_not_too_much);
  RUN_TEST(test_one_reading_too_high_is_not_enough);
  RUN_TEST(test_a_lamp_that_is_off_is_never_too_much_current);
  RUN_TEST(test_the_cut_for_too_much_current_outlives_a_restart);
  RUN_TEST(test_a_stored_cut_is_dropped_when_the_phototherapy_is_not_resumed);
  RUN_TEST(test_no_cut_stored_means_no_write);
  return UNITY_END();
}