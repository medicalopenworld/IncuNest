// The heater faults that outlive a restart, as pure logic (heater_lock.h,
// findings PRB-42 and PRB-88).
#include <cstdio>
#include <initializer_list>

#include <unity.h>

#include "common_enable.h"
#include "heater_cold_test.h"
#include "heater_lock.h"

namespace {
constexpr uint32_t kFault = 1u << ALARM_HEATER_FAULT;
constexpr uint32_t kStuck = 1u << ALARM_HEATER_STUCK_ON;
} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_nothing_stored_is_no_lock(void)
{
  for (bool cold : {true, false}) {
    HeaterLock lock;
    lock.begin(0, cold);
    TEST_ASSERT_FALSE(lock.active());
    TEST_ASSERT_FALSE(lock.dirty());
    TEST_ASSERT_EQUAL_UINT32(0, lock.takeAlarmsToDeclare());
    lock.onColdTestEnded(true);
    lock.onColdTestEnded(false);
    TEST_ASSERT_FALSE(lock.active());
    TEST_ASSERT_FALSE(lock.dirty());
    TEST_ASSERT_EQUAL_UINT32(0, lock.takeAlarmsToDeclare());
  }
}

void test_a_heater_fault_sets_the_lock_and_asks_to_store_it(void)
{
  HeaterLock lock;
  lock.begin(0, true);
  lock.onAlarm(ALARM_HEATER_FAULT);
  TEST_ASSERT_TRUE(lock.active());
  TEST_ASSERT_EQUAL_UINT8(kHeaterLockFault, lock.bits());
  TEST_ASSERT_TRUE(lock.dirty());
  lock.stored();
  TEST_ASSERT_FALSE(lock.dirty());
  // Declared again and again: nothing more to store.
  lock.onAlarm(ALARM_HEATER_FAULT);
  TEST_ASSERT_FALSE(lock.dirty());
  // The stuck heater adds its own bit.
  lock.onAlarm(ALARM_HEATER_STUCK_ON);
  TEST_ASSERT_EQUAL_UINT8(kHeaterLockAll, lock.bits());
  TEST_ASSERT_TRUE(lock.dirty());
  // The lock itself declares nothing: the alarm is already there.
  TEST_ASSERT_EQUAL_UINT32(0, lock.takeAlarmsToDeclare());
}

void test_other_alarms_set_no_lock(void)
{
  HeaterLock lock;
  lock.begin(0, false);
  for (int id = ALARM_NONE; id < ALARM_COUNT; ++id) {
    if (id == ALARM_HEATER_FAULT || id == ALARM_HEATER_STUCK_ON) {
      continue;
    }
    lock.onAlarm(static_cast<AlarmId>(id));
    TEST_ASSERT_FALSE_MESSAGE(lock.active(), "an alarm that is not of the heater set the lock");
  }
  // The fault of the current sensor goes by itself (finding PRB-41).
  TEST_ASSERT_EQUAL_UINT8(0, heaterLockBitOf(ALARM_HEATER_SENSOR_FAULT));
}

// Finding PRB-88: after a restart that resumes, the alarm is there again.
void test_a_restart_that_resumes_declares_the_alarms_again(void)
{
  HeaterLock lock;
  lock.begin(kHeaterLockFault, false);
  TEST_ASSERT_TRUE(lock.active());
  TEST_ASSERT_FALSE(lock.dirty());
  TEST_ASSERT_EQUAL_UINT32(kFault, lock.takeAlarmsToDeclare());
  TEST_ASSERT_EQUAL_UINT32(0, lock.takeAlarmsToDeclare()); // handed over once
  TEST_ASSERT_TRUE(lock.active());

  lock.begin(kHeaterLockStuck, false);
  TEST_ASSERT_EQUAL_UINT32(kStuck, lock.takeAlarmsToDeclare());
  lock.begin(kHeaterLockAll, false);
  TEST_ASSERT_EQUAL_UINT32(kFault | kStuck, lock.takeAlarmsToDeclare());

  // Any number of restarts: it stays. Nothing but a cold test lifts it.
  for (int i = 0; i < 5; ++i) {
    lock.begin(lock.bits(), false);
    TEST_ASSERT_EQUAL_UINT32(kFault | kStuck, lock.takeAlarmsToDeclare());
    TEST_ASSERT_TRUE(lock.active());
    TEST_ASSERT_FALSE(lock.dirty());
  }
}

// Finding PRB-42: switched off, checked, switched on, and the test passes.
void test_a_cold_start_whose_test_passes_lifts_the_lock(void)
{
  HeaterLock lock;
  lock.begin(kHeaterLockAll, true);
  // Until the test says so the lock holds, with no alarm yet.
  TEST_ASSERT_TRUE(lock.active());
  TEST_ASSERT_EQUAL_UINT32(0, lock.takeAlarmsToDeclare());
  lock.onColdTestEnded(true);
  TEST_ASSERT_FALSE(lock.active());
  TEST_ASSERT_TRUE(lock.dirty()); // 0 to be stored
  TEST_ASSERT_EQUAL_UINT8(0, lock.bits());
  TEST_ASSERT_EQUAL_UINT32(0, lock.takeAlarmsToDeclare());
}

void test_a_cold_start_whose_test_does_not_pass_keeps_it_and_says_so(void)
{
  HeaterLock lock;
  lock.begin(kHeaterLockStuck, true);
  lock.onColdTestEnded(false); // skipped, stopped, not possible or failed
  TEST_ASSERT_TRUE(lock.active());
  TEST_ASSERT_FALSE(lock.dirty());
  TEST_ASSERT_EQUAL_UINT32(kStuck, lock.takeAlarmsToDeclare());
  // A later test that passes on the same cold start still lifts it.
  lock.onColdTestEnded(true);
  TEST_ASSERT_FALSE(lock.active());
}

// The common enable of the actuators (common_enable.h): every combination of
// its ten inputs against the rules of SWR-01, SWR-02 and SWR-06, each written
// here on its own and not as the expression of the code.
void test_the_common_enable_obeys_each_rule_in_every_combination(void)
{
  int up = 0;
  for (unsigned bits = 0; bits < (1u << 10); bits++) {
    CommonEnableInputs in = {};
    in.fan_commanded      = (bits & (1u << 0)) != 0;
    in.fan_testing        = (bits & (1u << 1)) != 0;
    in.heater_pin_stuck   = (bits & (1u << 2)) != 0;
    in.lamp_pin_stuck     = (bits & (1u << 3)) != 0;
    in.heater_stuck       = (bits & (1u << 4)) != 0;
    in.lock_holds         = (bits & (1u << 5)) != 0;
    in.fan_must_cut       = (bits & (1u << 6)) != 0;
    in.fan_pwm_ready      = (bits & (1u << 7)) != 0;
    in.readback_ok        = (bits & (1u << 8)) != 0;
    in.shutting_down      = (bits & (1u << 9)) != 0;
    const CommonEnableDecision d = commonEnableDecide(in);
    char msg[32];
    snprintf(msg, sizeof(msg), "inputs 0x%03x", bits);

    // Nobody needs it: down.
    if (!in.fan_commanded && !in.fan_testing) {
      TEST_ASSERT_FALSE_MESSAGE(d.enable, msg);
      TEST_ASSERT_FALSE_MESSAGE(d.interlock, msg);
    }
    // SWR-01 and SWR-06: nothing brings it up, the start-up test of the fan
    // included.
    if (in.heater_stuck || in.lock_holds) {
      TEST_ASSERT_FALSE_MESSAGE(d.enable, msg);
    }
    // SWR-02: an alarm that cuts the fan brings it down, except for the
    // start-up test of the fan.
    if (in.fan_must_cut && !in.fan_testing) {
      TEST_ASSERT_FALSE_MESSAGE(d.enable, msg);
      TEST_ASSERT_TRUE_MESSAGE(d.shed, msg);
    } else {
      TEST_ASSERT_FALSE_MESSAGE(d.shed, msg);
    }
    // A heater or lamp pin that does not go low, an output that is not
    // usable, a read-back that does not work, a unit shutting down: down.
    if (in.heater_pin_stuck || in.lamp_pin_stuck || !in.fan_pwm_ready || !in.readback_ok || in.shutting_down) {
      TEST_ASSERT_FALSE_MESSAGE(d.enable, msg);
    }
    const bool needed = in.fan_commanded || in.fan_testing;
    TEST_ASSERT_EQUAL_MESSAGE(needed && (in.heater_pin_stuck || in.lamp_pin_stuck), d.interlock, msg);
    // With nothing against it, it goes up whenever it is needed.
    const bool nothing_against = !in.heater_stuck && !in.lock_holds && !in.heater_pin_stuck &&
                                 !in.lamp_pin_stuck && in.fan_pwm_ready && in.readback_ok &&
                                 !in.shutting_down && !(in.fan_must_cut && !in.fan_testing);
    TEST_ASSERT_EQUAL_MESSAGE(needed && nothing_against, d.enable, msg);
    up += d.enable ? 1 : 0;
  }
  // fan ordered or tested (3 ways), must_cut free while testing (2 of them)
  // and held to 0 with the fan only ordered: 2 * 2 + 1 = 5.
  TEST_ASSERT_EQUAL_INT(5, up);
}

// The lock and the enable together, as the control task joins them.
void test_the_stored_lock_of_the_stuck_heater_holds_the_enable_down(void)
{
  CommonEnableInputs in = {};
  in.fan_commanded      = true;
  in.fan_pwm_ready      = true;
  in.readback_ok        = true;
  HeaterLock lock;
  // A restart that resumes: held down, whatever orders the fan.
  lock.begin(kHeaterLockStuck, false);
  in.lock_holds = lock.holdsEnable();
  TEST_ASSERT_FALSE(commonEnableDecide(in).enable);
  in.fan_testing = true;
  TEST_ASSERT_FALSE(commonEnableDecide(in).enable);
  // A power-on: free for the start-up tests.
  lock.begin(kHeaterLockStuck, true);
  in.lock_holds = lock.holdsEnable();
  TEST_ASSERT_TRUE(commonEnableDecide(in).enable);
  // The fault of the heater alone never holds the enable: it only forbids heat.
  lock.begin(kHeaterLockFault, false);
  in.lock_holds  = lock.holdsEnable();
  in.fan_testing = false;
  TEST_ASSERT_TRUE(lock.active());
  TEST_ASSERT_TRUE(commonEnableDecide(in).enable);
}

// Review of 2026-12-26: a brownout is a cold start nobody asked for, and a
// heater stuck on is a reason for one.
void test_a_brownout_with_the_stuck_heater_kept_runs_no_test(void)
{
  // Power-on: the tests run whatever is kept.
  TEST_ASSERT_TRUE(heaterLockColdStart(0, true, false));
  TEST_ASSERT_TRUE(heaterLockColdStart(kHeaterLockStuck, true, false));
  TEST_ASSERT_TRUE(heaterLockColdStart(kHeaterLockAll, true, false));
  // Brownout: not with the stuck heater kept.
  TEST_ASSERT_TRUE(heaterLockColdStart(0, true, true));
  TEST_ASSERT_TRUE(heaterLockColdStart(kHeaterLockFault, true, true));
  TEST_ASSERT_FALSE(heaterLockColdStart(kHeaterLockStuck, true, true));
  TEST_ASSERT_FALSE(heaterLockColdStart(kHeaterLockAll, true, true));
  // A restart that resumes was never a cold start.
  TEST_ASSERT_FALSE(heaterLockColdStart(0, false, false));
  TEST_ASSERT_FALSE(heaterLockColdStart(kHeaterLockStuck, false, false));

  // What the lock then does: the enable held open and the alarm at once.
  HeaterLock lock;
  lock.begin(kHeaterLockStuck, heaterLockColdStart(kHeaterLockStuck, true, true));
  TEST_ASSERT_TRUE(lock.active());
  TEST_ASSERT_TRUE(lock.holdsEnable());
  TEST_ASSERT_EQUAL_UINT32(kStuck, lock.takeAlarmsToDeclare());
  // After a power-on the enable is free for the tests, as before.
  lock.begin(kHeaterLockStuck, heaterLockColdStart(kHeaterLockStuck, true, false));
  TEST_ASSERT_FALSE(lock.holdsEnable());
  TEST_ASSERT_EQUAL_UINT32(0, lock.takeAlarmsToDeclare());
}

void test_a_test_that_fails_with_no_lock_declares_nothing_by_itself(void)
{
  // The test declares its own fault; the lock adds nothing to it.
  HeaterLock lock;
  lock.begin(0, true);
  lock.onColdTestEnded(false);
  TEST_ASSERT_EQUAL_UINT32(0, lock.takeAlarmsToDeclare());
  lock.onAlarm(ALARM_HEATER_FAULT);
  TEST_ASSERT_TRUE(lock.active());
  TEST_ASSERT_TRUE(lock.dirty());
}

void test_stored_bits_that_mean_nothing_are_dropped(void)
{
  HeaterLock lock;
  lock.begin(0xF0, false);
  TEST_ASSERT_FALSE(lock.active());
  TEST_ASSERT_TRUE(lock.dirty()); // rewritten clean
  TEST_ASSERT_EQUAL_UINT32(0, lock.takeAlarmsToDeclare());
  lock.begin(0xF0 | kHeaterLockFault, false);
  TEST_ASSERT_EQUAL_UINT8(kHeaterLockFault, lock.bits());
  TEST_ASSERT_EQUAL_UINT32(kFault, lock.takeAlarmsToDeclare());
}

// The stuck heater keeps the common enable open after a restart, as before
// it: with its switch failed short, the enable is all that stops the heater.
void test_the_stuck_heater_holds_the_enable_but_not_during_the_cold_tests(void)
{
  HeaterLock lock;
  lock.begin(kHeaterLockStuck, false);
  TEST_ASSERT_TRUE(lock.holdsEnable());

  // A heater fault alone never holds the enable: the fan must keep running.
  lock.begin(kHeaterLockFault, false);
  TEST_ASSERT_FALSE(lock.holdsEnable());

  // On a cold start the tests need the enable; they say what follows.
  lock.begin(kHeaterLockStuck, true);
  TEST_ASSERT_TRUE(lock.active());
  TEST_ASSERT_FALSE(lock.holdsEnable());
  lock.onColdTestEnded(false);
  TEST_ASSERT_TRUE(lock.holdsEnable());

  lock.begin(kHeaterLockStuck, true);
  lock.onColdTestEnded(true);
  TEST_ASSERT_FALSE(lock.holdsEnable());

  // Found in this session: held from the first moment.
  lock.begin(0, false);
  lock.onAlarm(ALARM_HEATER_STUCK_ON);
  TEST_ASSERT_TRUE(lock.holdsEnable());
}

void test_the_bench_lifts_it(void)
{
  HeaterLock lock;
  lock.begin(kHeaterLockAll, false);
  lock.clearFromBench();
  TEST_ASSERT_FALSE(lock.active());
  TEST_ASSERT_FALSE(lock.holdsEnable());
  TEST_ASSERT_TRUE(lock.dirty());
  TEST_ASSERT_EQUAL_UINT32(0, lock.takeAlarmsToDeclare());
  lock.stored();
  // With nothing to lift, nothing to store.
  lock.clearFromBench();
  TEST_ASSERT_FALSE(lock.dirty());
}

// The whole story, with the stored byte carried from one start to the next.
void test_from_the_fault_to_the_cold_start_that_clears_it(void)
{
  uint8_t nvs = 0;
  auto store  = [&nvs](HeaterLock &l) {
    if (l.dirty()) {
      nvs = l.bits();
      l.stored();
    }
  };
  HeaterLock a; // the session that finds the fault
  a.begin(nvs, true);
  a.onColdTestEnded(false); // its test fails, and declares the fault itself
  a.onAlarm(ALARM_HEATER_FAULT);
  store(a);
  TEST_ASSERT_EQUAL_UINT8(kHeaterLockFault, nvs);

  HeaterLock b; // the watchdog restarts the unit: the therapy resumes
  b.begin(nvs, false);
  TEST_ASSERT_TRUE(b.active());
  TEST_ASSERT_EQUAL_UINT32(kFault, b.takeAlarmsToDeclare());
  b.onAlarm(ALARM_HEATER_FAULT); // the declaration comes back to the lock
  store(b);
  TEST_ASSERT_EQUAL_UINT8(kHeaterLockFault, nvs);

  HeaterLock c; // switched off and on, with the fault still there
  c.begin(nvs, true);
  TEST_ASSERT_TRUE(c.active());
  c.onColdTestEnded(false);
  TEST_ASSERT_EQUAL_UINT32(kFault, c.takeAlarmsToDeclare());
  store(c);
  TEST_ASSERT_EQUAL_UINT8(kHeaterLockFault, nvs);

  HeaterLock d; // wiring checked, switched on: the test passes
  d.begin(nvs, true);
  d.onColdTestEnded(true);
  TEST_ASSERT_FALSE(d.active());
  store(d);
  TEST_ASSERT_EQUAL_UINT8(0, nvs);

  HeaterLock e; // and a later restart finds nothing
  e.begin(nvs, false);
  TEST_ASSERT_FALSE(e.active());
  TEST_ASSERT_EQUAL_UINT32(0, e.takeAlarmsToDeclare());
}

// ---- The test of the heater that a cold start owes (finding PRB-125) ----------

void test_a_restart_that_resumes_owes_no_test(void)
{
  HeaterColdTest t;
  TEST_ASSERT_FALSE(t.owed());
  t.begin(false);
  TEST_ASSERT_FALSE(t.owed());
  for (uint32_t now = 0; now < 20000; now += 100) {
    TEST_ASSERT_FALSE(t.retry(true, true, now));
  }
}

void test_a_cold_start_owes_the_test_until_its_verdict(void)
{
  HeaterColdTest t;
  t.begin(true);
  TEST_ASSERT_TRUE(t.owed());
  t.onVerdict();
  TEST_ASSERT_FALSE(t.owed());
  TEST_ASSERT_FALSE(t.retry(true, true, 0));
  TEST_ASSERT_FALSE(t.retry(true, true, 60000));
}

void test_the_owed_test_is_asked_again_with_a_fan_that_turns(void)
{
  HeaterColdTest t;
  t.begin(true);
  // The fan did not pass its test: the unit sits idle, the fan is off.
  for (uint32_t now = 0; now < 600000; now += 100) {
    TEST_ASSERT_FALSE(t.retry(true, false, now));
  }
  TEST_ASSERT_TRUE(t.owed());
  // The operator switches something on: the fan turns. Not at once.
  uint32_t now = 600000;
  TEST_ASSERT_FALSE(t.retry(true, true, now));
  for (; now < 600000 + kHeaterColdTestFanProofMs; now += 100) {
    TEST_ASSERT_FALSE(t.retry(true, true, now));
  }
  TEST_ASSERT_TRUE(t.retry(true, true, now));
  TEST_ASSERT_TRUE(t.owed()); // until the verdict
  // The test runs (not clear), and is stopped by an alarm: owed still, and
  // the fan has to show itself again for the whole time.
  now += 100;
  TEST_ASSERT_FALSE(t.retry(false, true, now));
  const uint32_t back = now + 100;
  for (now = back; now < back + kHeaterColdTestFanProofMs; now += 100) {
    TEST_ASSERT_FALSE(t.retry(true, true, now));
  }
  TEST_ASSERT_TRUE(t.retry(true, true, now));
  t.onVerdict();
  TEST_ASSERT_FALSE(t.retry(true, true, now + 10000));
}

void test_the_fan_has_to_turn_without_a_gap(void)
{
  HeaterColdTest t;
  t.begin(true);
  uint32_t now = 1000;
  for (int round = 0; round < 5; ++round) {
    for (uint32_t k = 0; k < kHeaterColdTestFanProofMs; k += 100, now += 100) {
      TEST_ASSERT_FALSE(t.retry(true, true, now));
    }
    // One cycle with the fan slow, or with an alarm cutting the heater.
    TEST_ASSERT_FALSE(t.retry(round % 2 == 0, round % 2 != 0, now));
    now += 100;
  }
  // Across the wrap of the 32-bit clock.
  now = UINT32_MAX - 1000;
  TEST_ASSERT_FALSE(t.retry(true, true, now));
  TEST_ASSERT_FALSE(t.retry(true, true, now + 2000)); // 2 s later, wrapped
  TEST_ASSERT_TRUE(t.retry(true, true, now + kHeaterColdTestFanProofMs));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_nothing_stored_is_no_lock);
  RUN_TEST(test_a_heater_fault_sets_the_lock_and_asks_to_store_it);
  RUN_TEST(test_other_alarms_set_no_lock);
  RUN_TEST(test_a_restart_that_resumes_declares_the_alarms_again);
  RUN_TEST(test_a_cold_start_whose_test_passes_lifts_the_lock);
  RUN_TEST(test_a_cold_start_whose_test_does_not_pass_keeps_it_and_says_so);
  RUN_TEST(test_the_common_enable_obeys_each_rule_in_every_combination);
  RUN_TEST(test_the_stored_lock_of_the_stuck_heater_holds_the_enable_down);
  RUN_TEST(test_a_brownout_with_the_stuck_heater_kept_runs_no_test);
  RUN_TEST(test_a_test_that_fails_with_no_lock_declares_nothing_by_itself);
  RUN_TEST(test_stored_bits_that_mean_nothing_are_dropped);
  RUN_TEST(test_the_stuck_heater_holds_the_enable_but_not_during_the_cold_tests);
  RUN_TEST(test_the_bench_lifts_it);
  RUN_TEST(test_from_the_fault_to_the_cold_start_that_clears_it);
  RUN_TEST(test_a_restart_that_resumes_owes_no_test);
  RUN_TEST(test_a_cold_start_owes_the_test_until_its_verdict);
  RUN_TEST(test_the_owed_test_is_asked_again_with_a_fan_that_turns);
  RUN_TEST(test_the_fan_has_to_turn_without_a_gap);
  return UNITY_END();
}
