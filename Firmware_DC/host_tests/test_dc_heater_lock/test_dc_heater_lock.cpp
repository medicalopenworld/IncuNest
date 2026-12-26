// The heater faults that outlive a restart, as pure logic (heater_lock.h,
// findings H-42 and H-88).
#include <initializer_list>

#include <unity.h>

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
  // The fault of the current sensor goes by itself (finding H-41).
  TEST_ASSERT_EQUAL_UINT8(0, heaterLockBitOf(ALARM_HEATER_SENSOR_FAULT));
}

// Finding H-88: after a restart that resumes, the alarm is there again.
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

// Finding H-42: switched off, checked, switched on, and the test passes.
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

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_nothing_stored_is_no_lock);
  RUN_TEST(test_a_heater_fault_sets_the_lock_and_asks_to_store_it);
  RUN_TEST(test_other_alarms_set_no_lock);
  RUN_TEST(test_a_restart_that_resumes_declares_the_alarms_again);
  RUN_TEST(test_a_cold_start_whose_test_passes_lifts_the_lock);
  RUN_TEST(test_a_cold_start_whose_test_does_not_pass_keeps_it_and_says_so);
  RUN_TEST(test_a_test_that_fails_with_no_lock_declares_nothing_by_itself);
  RUN_TEST(test_stored_bits_that_mean_nothing_are_dropped);
  RUN_TEST(test_the_stuck_heater_holds_the_enable_but_not_during_the_cold_tests);
  RUN_TEST(test_the_bench_lifts_it);
  RUN_TEST(test_from_the_fault_to_the_cold_start_that_clears_it);
  return UNITY_END();
}
