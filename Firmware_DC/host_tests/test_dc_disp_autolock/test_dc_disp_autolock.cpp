// When the display locks and how it unlocks (stage D3, disp_autolock of
// incunest_dc_display_logic). Times: 20 s and 5 s of the current display; a hold
// of 2 s, as its text says (it holds 1.5 s).
#include <unity.h>

#include "disp_autolock.h"

using Mode = DispAutolock::Mode;

void setUp(void) {}
void tearDown(void) {}

namespace {

// Locked at t = 30000 by 20 s without a touch (touch at 10000).
DispAutolock lockedAt30s()
{
  DispAutolock a;
  a.poll(30000, 20000, false);
  TEST_ASSERT_TRUE(a.locked());
  return a;
}

} // namespace

void test_constants_of_the_current_display(void)
{
  TEST_ASSERT_EQUAL_UINT32(20000, DispAutolock::kAutoLockMs);
  TEST_ASSERT_EQUAL_UINT32(5000, DispAutolock::kPromptMs);
  TEST_ASSERT_EQUAL_UINT32(2000, DispAutolock::kHoldMs);
}

void test_locks_after_20_s_without_a_touch(void)
{
  DispAutolock a;
  TEST_ASSERT_FALSE(a.locked());
  a.poll(25000, 19999, false);
  TEST_ASSERT_FALSE(a.locked());
  a.poll(25001, 20000, false);
  TEST_ASSERT_EQUAL(Mode::Locked, a.mode());
}

void test_hold_off_keeps_it_unlocked_and_restarts_the_20_s(void)
{
  DispAutolock a;
  // Alarm list open from 1 s to 60 s, nobody touching.
  for (uint32_t t = 1000; t <= 60000; t += 200) {
    a.poll(t, t, true);
  }
  TEST_ASSERT_FALSE(a.locked());
  a.poll(79800, 79800, false);
  TEST_ASSERT_FALSE(a.locked()); // 19.8 s since it closed
  a.poll(80000, 80000, false);
  TEST_ASSERT_TRUE(a.locked());
}

void test_padlock_locks_at_once(void)
{
  DispAutolock a;
  a.lockNow();
  TEST_ASSERT_EQUAL(Mode::Locked, a.mode());
}

void test_touch_opens_the_prompt_and_it_closes_after_5_s(void)
{
  DispAutolock a = lockedAt30s();
  a.touchLockScreen(31000);
  TEST_ASSERT_EQUAL(Mode::Prompt, a.mode());
  TEST_ASSERT_TRUE(a.locked()); // the prompt is still locked
  a.poll(35999, 0, false);
  TEST_ASSERT_EQUAL(Mode::Prompt, a.mode());
  a.poll(36000, 0, false);
  TEST_ASSERT_EQUAL(Mode::Locked, a.mode());
}

void test_touch_outside_the_open_prompt_closes_it(void)
{
  DispAutolock a = lockedAt30s();
  a.touchLockScreen(31000);
  a.touchLockScreen(32000);
  TEST_ASSERT_EQUAL(Mode::Locked, a.mode());
}

void test_holding_2_s_unlocks(void)
{
  DispAutolock a = lockedAt30s();
  a.touchLockScreen(31000);
  a.holdStart(31200);
  a.poll(32000, 0, false);
  TEST_ASSERT_EQUAL_UINT32(400, a.holdPermille(32000));
  a.poll(33199, 0, false);
  TEST_ASSERT_EQUAL(Mode::Prompt, a.mode());
  a.poll(33200, 0, false);
  TEST_ASSERT_EQUAL(Mode::Unlocked, a.mode());
  TEST_ASSERT_EQUAL_UINT32(0, a.holdPermille(33200));
}

void test_a_hold_longer_than_5_s_from_the_touch_still_counts(void)
{
  // The 5 s of the prompt do not run while the finger is down.
  DispAutolock a = lockedAt30s();
  a.touchLockScreen(31000);
  a.holdStart(35500);
  a.poll(37000, 0, false);
  TEST_ASSERT_EQUAL(Mode::Prompt, a.mode());
  a.poll(37500, 0, false);
  TEST_ASSERT_EQUAL(Mode::Unlocked, a.mode());
}

void test_letting_go_early_starts_again_from_zero(void)
{
  DispAutolock a = lockedAt30s();
  a.touchLockScreen(31000);
  a.holdStart(31000);
  a.poll(32000, 0, false);
  a.holdEnd(32000);
  TEST_ASSERT_EQUAL_UINT32(0, a.holdPermille(32100));
  a.holdStart(33000);
  a.poll(34500, 0, false);
  TEST_ASSERT_EQUAL(Mode::Prompt, a.mode());
  a.poll(35000, 0, false);
  TEST_ASSERT_EQUAL(Mode::Unlocked, a.mode());
}

void test_the_5_s_restart_from_the_release(void)
{
  DispAutolock a = lockedAt30s();
  a.touchLockScreen(31000);
  a.holdStart(34000);
  a.holdEnd(35000);
  a.poll(39999, 0, false);
  TEST_ASSERT_EQUAL(Mode::Prompt, a.mode());
  a.poll(40000, 0, false);
  TEST_ASSERT_EQUAL(Mode::Locked, a.mode());
}

void test_a_hold_without_the_prompt_does_nothing(void)
{
  DispAutolock a = lockedAt30s();
  a.holdStart(31000);
  a.poll(40000, 0, false);
  TEST_ASSERT_EQUAL(Mode::Locked, a.mode());
}

void test_after_unlocking_20_s_more_before_it_locks_again(void)
{
  DispAutolock a = lockedAt30s();
  a.touchLockScreen(31000);
  a.holdStart(31000);
  a.poll(33000, 0, false);
  TEST_ASSERT_FALSE(a.locked());
  // The finger left at 33000: the panel counts from there.
  a.poll(52999, 19999, false);
  TEST_ASSERT_FALSE(a.locked());
  a.poll(53000, 20000, false);
  TEST_ASSERT_TRUE(a.locked());
}

void test_the_clock_may_wrap(void)
{
  DispAutolock a;
  a.poll(0xFFFFF000u, 0, true);
  a.poll(0xFFFFF000u + 19999u, 19999, false);
  TEST_ASSERT_FALSE(a.locked());
  a.poll(0xFFFFF000u + 20000u, 20000, false); // wraps past zero
  TEST_ASSERT_TRUE(a.locked());
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_constants_of_the_current_display);
  RUN_TEST(test_locks_after_20_s_without_a_touch);
  RUN_TEST(test_hold_off_keeps_it_unlocked_and_restarts_the_20_s);
  RUN_TEST(test_padlock_locks_at_once);
  RUN_TEST(test_touch_opens_the_prompt_and_it_closes_after_5_s);
  RUN_TEST(test_touch_outside_the_open_prompt_closes_it);
  RUN_TEST(test_holding_2_s_unlocks);
  RUN_TEST(test_a_hold_longer_than_5_s_from_the_touch_still_counts);
  RUN_TEST(test_letting_go_early_starts_again_from_zero);
  RUN_TEST(test_the_5_s_restart_from_the_release);
  RUN_TEST(test_a_hold_without_the_prompt_does_nothing);
  RUN_TEST(test_after_unlocking_20_s_more_before_it_locks_again);
  RUN_TEST(test_the_clock_may_wrap);
  return UNITY_END();
}
