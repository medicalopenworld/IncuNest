// The timer of the phototherapy as pure logic (phototherapy_timer.h).
#include <unity.h>

#include "phototherapy_timer.h"

namespace {

constexpr uint32_t kT0 = 10000;

// The board and a display that sends back, cut to the minute, the time the
// board has just sent (hmi_msg.photoMinutesRemaining = st.photoMinutesRemaining).
struct Rig {
  PhototherapyTimer timer;
  uint32_t t   = kT0;
  int stores   = 0;
  int forgets  = 0;
  int starts   = 0;
  int last_stored = -1;
  bool expired = false;

  void note(const PhotoTimerEvents &ev)
  {
    if (ev.store) {
      stores++;
      last_stored = ev.minutes;
    }
    if (ev.forget) {
      forgets++;
    }
    if (ev.started) {
      starts++;
    }
    if (ev.expired) {
      expired = true;
    }
  }

  PhotoTimerEvents cmd(bool photo, int minutes)
  {
    const PhotoTimerEvents ev = timer.command(photo, minutes, t);
    note(ev);
    return ev;
  }

  // `s` seconds with the board ticking every 10 ms and the display echoing
  // once a second.
  void runWithEcho(uint32_t s)
  {
    for (uint32_t i = 0; i < s * 100; ++i) {
      t += 10;
      note(timer.tick(t));
      if (i % 100 == 99 && !expired) {
        const int echoed = static_cast<int>(timer.remainingField(t)); // MM of MM.SS
        cmd(true, echoed);
      }
    }
  }

  void run(uint32_t s)
  {
    for (uint32_t i = 0; i < s * 100; ++i) {
      t += 10;
      note(timer.tick(t));
    }
  }
};

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_without_a_timer_nothing_happens(void)
{
  Rig rig;
  rig.run(3600);
  TEST_ASSERT_FALSE(rig.timer.active());
  TEST_ASSERT_FALSE(rig.expired);
  TEST_ASSERT_EQUAL_INT(0, rig.stores);
  TEST_ASSERT_EQUAL_DOUBLE(0.0, rig.timer.remainingField(rig.t));
}

void test_minutes_arm_the_timer_and_are_stored_at_once(void)
{
  Rig rig;
  const PhotoTimerEvents ev = rig.cmd(true, 240);
  TEST_ASSERT_TRUE(ev.photo_on);
  TEST_ASSERT_TRUE(ev.started);
  TEST_ASSERT_TRUE(ev.store);
  TEST_ASSERT_EQUAL_INT(240, ev.minutes);
  TEST_ASSERT_TRUE(rig.timer.active());
  TEST_ASSERT_EQUAL_INT32(240 * 60, rig.timer.remainingSeconds(rig.t));
}

void test_the_field_of_the_state_is_minutes_dot_seconds(void)
{
  Rig rig;
  rig.cmd(true, 20);
  rig.run(87); // 1 min 27 s gone
  TEST_ASSERT_DOUBLE_WITHIN(0.001, 18.33, rig.timer.remainingField(rig.t));
}

void test_the_echo_of_the_display_does_not_re_arm(void)
{
  Rig rig;
  rig.cmd(true, 240);
  rig.runWithEcho(600);
  TEST_ASSERT_EQUAL_INT(1, rig.starts);
  TEST_ASSERT_EQUAL_INT32(230 * 60, rig.timer.remainingSeconds(rig.t));
}

void test_a_real_change_of_the_minutes_re_arms(void)
{
  Rig rig;
  rig.cmd(true, 240);
  rig.run(30);
  TEST_ASSERT_FALSE(rig.cmd(true, 239).started); // inside the margin
  TEST_ASSERT_FALSE(rig.cmd(true, 241).started);
  const PhotoTimerEvents ev = rig.cmd(true, 200);
  TEST_ASSERT_TRUE(ev.started);
  TEST_ASSERT_TRUE(ev.store);
  TEST_ASSERT_EQUAL_INT(200, ev.minutes);
  TEST_ASSERT_EQUAL_INT32(200 * 60, rig.timer.remainingSeconds(rig.t));
  TEST_ASSERT_TRUE(rig.cmd(true, 260).started);
}

void test_the_time_left_is_stored_every_minute_rounded_up(void)
{
  Rig rig;
  rig.cmd(true, 240);
  TEST_ASSERT_EQUAL_INT(1, rig.stores);
  rig.run(60);
  TEST_ASSERT_EQUAL_INT(1, rig.stores);
  rig.run(1);
  TEST_ASSERT_EQUAL_INT(2, rig.stores);
  TEST_ASSERT_EQUAL_INT(239, rig.last_stored);
  rig.run(600);
  TEST_ASSERT_INT_WITHIN(1, 11, rig.stores);
  TEST_ASSERT_INT_WITHIN(1, 229, rig.last_stored);
}

void test_it_expires_with_the_display_echoing_to_the_end(void)
{
  Rig rig;
  rig.cmd(true, 120);
  rig.runWithEcho(120 * 60 - 1);
  TEST_ASSERT_FALSE(rig.expired);
  TEST_ASSERT_TRUE(rig.timer.active());
  TEST_ASSERT_EQUAL_INT(1, rig.starts);
  const int forgets = rig.forgets;
  rig.run(1);
  TEST_ASSERT_TRUE(rig.expired);
  TEST_ASSERT_FALSE(rig.timer.active());
  TEST_ASSERT_EQUAL_INT(forgets + 1, rig.forgets);
  TEST_ASSERT_EQUAL_DOUBLE(0.0, rig.timer.remainingField(rig.t));
}

void test_off_stops_the_timer_and_clears_the_store(void)
{
  Rig rig;
  rig.cmd(true, 240);
  rig.run(30);
  const PhotoTimerEvents ev = rig.cmd(false, 0);
  TEST_ASSERT_FALSE(ev.photo_on);
  TEST_ASSERT_TRUE(ev.stopped);
  TEST_ASSERT_TRUE(ev.forget);
  TEST_ASSERT_FALSE(rig.timer.active());
  rig.run(240 * 60);
  TEST_ASSERT_FALSE(rig.expired);
  // Every `off` sweeps the store, also with no timer running.
  const PhotoTimerEvents again = rig.cmd(false, 0);
  TEST_ASSERT_FALSE(again.stopped);
  TEST_ASSERT_TRUE(again.forget);
}

void test_on_without_minutes_leaves_a_running_timer_alone(void)
{
  Rig rig;
  rig.cmd(true, 120);
  rig.run(30);
  const PhotoTimerEvents ev = rig.cmd(true, 0);
  TEST_ASSERT_TRUE(ev.photo_on);
  TEST_ASSERT_FALSE(ev.stopped);
  TEST_ASSERT_FALSE(ev.forget);
  TEST_ASSERT_TRUE(rig.timer.active());
  TEST_ASSERT_EQUAL_INT32(120 * 60 - 30, rig.timer.remainingSeconds(rig.t));
}

void test_a_session_without_a_timer_does_not_inherit_a_stored_time(void)
{
  Rig rig;
  const PhotoTimerEvents first = rig.cmd(true, 0); // from off
  TEST_ASSERT_TRUE(first.photo_on);
  TEST_ASSERT_TRUE(first.forget);
  TEST_ASSERT_FALSE(rig.timer.active());
  const PhotoTimerEvents next = rig.cmd(true, 0);
  TEST_ASSERT_TRUE(next.photo_on);
  TEST_ASSERT_FALSE(next.forget);
  rig.run(24 * 3600);
  TEST_ASSERT_FALSE(rig.expired);
}

void test_after_the_expiry_a_late_line_does_not_light_the_lamp_again(void)
{
  Rig rig;
  rig.cmd(true, 120);
  rig.run(120 * 60);
  TEST_ASSERT_TRUE(rig.expired);
  PhotoTimerEvents ev = rig.cmd(true, 0); // the line the display had on its way
  TEST_ASSERT_FALSE(ev.photo_on);
  TEST_ASSERT_TRUE(ev.filtered_log);
  for (int i = 0; i < 10; ++i) {
    ev = rig.cmd(true, 0);
    TEST_ASSERT_FALSE(ev.photo_on);
    TEST_ASSERT_FALSE(ev.filtered_log); // said once
  }
  TEST_ASSERT_FALSE(rig.cmd(false, 0).photo_on); // the display learned of it
  TEST_ASSERT_TRUE(rig.cmd(true, 0).photo_on);   // a new order of the operator
}

void test_after_the_expiry_a_new_session_with_minutes_is_taken_at_once(void)
{
  Rig rig;
  rig.cmd(true, 120);
  rig.run(120 * 60);
  TEST_ASSERT_TRUE(rig.expired);
  const PhotoTimerEvents ev = rig.cmd(true, 140);
  TEST_ASSERT_TRUE(ev.photo_on);
  TEST_ASSERT_TRUE(ev.started);
  TEST_ASSERT_EQUAL_INT32(140 * 60, rig.timer.remainingSeconds(rig.t));
}

void test_a_restored_timer_goes_on_and_the_echo_does_not_eat_it(void)
{
  Rig rig;
  rig.timer.restore(15, rig.t);
  TEST_ASSERT_TRUE(rig.timer.active());
  // The defect of the current firmware before its fix: from 15 minutes to 1
  // in 26 s, a whole minute lost in every echo.
  rig.runWithEcho(60);
  TEST_ASSERT_EQUAL_INT(0, rig.starts);
  TEST_ASSERT_EQUAL_INT32(14 * 60, rig.timer.remainingSeconds(rig.t));
  rig.runWithEcho(14 * 60);
  TEST_ASSERT_TRUE(rig.expired);
}

void test_nothing_stored_restores_nothing(void)
{
  Rig rig;
  rig.timer.restore(0, rig.t);
  TEST_ASSERT_FALSE(rig.timer.active());
  rig.timer.restore(-3, rig.t);
  TEST_ASSERT_FALSE(rig.timer.active());
}

void test_the_longest_timer_runs_its_10_hours(void)
{
  Rig rig;
  rig.cmd(true, PHOTO_TIMER_MAX_MINUTES);
  rig.run(600 * 60 - 1);
  TEST_ASSERT_FALSE(rig.expired);
  rig.run(1);
  TEST_ASSERT_TRUE(rig.expired);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_without_a_timer_nothing_happens);
  RUN_TEST(test_minutes_arm_the_timer_and_are_stored_at_once);
  RUN_TEST(test_the_field_of_the_state_is_minutes_dot_seconds);
  RUN_TEST(test_the_echo_of_the_display_does_not_re_arm);
  RUN_TEST(test_a_real_change_of_the_minutes_re_arms);
  RUN_TEST(test_the_time_left_is_stored_every_minute_rounded_up);
  RUN_TEST(test_it_expires_with_the_display_echoing_to_the_end);
  RUN_TEST(test_off_stops_the_timer_and_clears_the_store);
  RUN_TEST(test_on_without_minutes_leaves_a_running_timer_alone);
  RUN_TEST(test_a_session_without_a_timer_does_not_inherit_a_stored_time);
  RUN_TEST(test_after_the_expiry_a_late_line_does_not_light_the_lamp_again);
  RUN_TEST(test_after_the_expiry_a_new_session_with_minutes_is_taken_at_once);
  RUN_TEST(test_a_restored_timer_goes_on_and_the_echo_does_not_eat_it);
  RUN_TEST(test_nothing_stored_restores_nothing);
  RUN_TEST(test_the_longest_timer_runs_its_10_hours);
  return UNITY_END();
}