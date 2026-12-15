// The net that keeps the picture of the RGB panel in its place (disp_lcd_sync
// of incunest_dc_display_logic): the transfer is restarted only in a VSYNC
// interrupt that came in time, after one that came out of its time, on
// request, or when frames were not sent whole.
#include <unity.h>

#include "disp_lcd_sync.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

constexpr uint32_t kFramePclk = 820 * 500;
constexpr uint32_t kPclkHz    = 20000000;
constexpr int64_t kT          = 20500; // microseconds
constexpr int64_t kT0         = 1000000;

// n frames in time from t (the first call at t), each sent whole, none of
// them restarting anything.
int64_t run(DispLcdSync &s, int64_t t, int n)
{
  for (int i = 0; i < n; i++) {
    TEST_ASSERT_FALSE(s.vsync(t));
    s.frameDone();
    t += kT;
  }
  return t;
}

// Past the frames in which the reference is found.
int64_t warm(DispLcdSync &s)
{
  return run(s, kT0, static_cast<int>(DispLcdSync::kWarmFrames) + 10);
}

void test_frames_in_time_restart_nothing(void)
{
  DispLcdSync s(kFramePclk, kPclkHz);
  s.poll(0);
  run(s, kT0, 1000);
  s.poll(4000);
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(1000, st.frames);
  TEST_ASSERT_EQUAL_UINT32(1000, st.done);
  TEST_ASSERT_EQUAL_UINT32(0, st.late);
  TEST_ASSERT_EQUAL_UINT32(0, st.restarts);
  TEST_ASSERT_EQUAL_UINT32(0, st.mismatches);
  TEST_ASSERT_FALSE(st.pending);
}

void test_a_request_is_done_at_the_next_vsync_in_time_once(void)
{
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  s.request();
  TEST_ASSERT_TRUE(s.stats().pending);
  TEST_ASSERT_TRUE(s.vsync(t));
  TEST_ASSERT_FALSE(s.vsync(t + kT));
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(1, st.requests);
  TEST_ASSERT_EQUAL_UINT32(1, st.restarts);
  TEST_ASSERT_FALSE(st.pending);
}

void test_nothing_is_restarted_while_the_reference_is_found(void)
{
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = run(s, kT0, 5);
  s.request();
  for (uint32_t i = 5; i <= DispLcdSync::kWarmFrames; i++) {
    TEST_ASSERT_FALSE(s.vsync(t));
    t += kT;
  }
  TEST_ASSERT_TRUE(s.vsync(t));
}

void test_the_reference_is_found_after_a_late_start(void)
{
  // The first interrupt seen is itself late: the reference comes down to
  // where the others are.
  DispLcdSync s(kFramePclk, kPclkHz);
  TEST_ASSERT_FALSE(s.vsync(kT0 + 300));
  int64_t t = kT0 + kT;
  for (uint32_t i = 0; i < DispLcdSync::kWarmFrames; i++) {
    TEST_ASSERT_FALSE(s.vsync(t));
    t += kT;
  }
  s.request();
  TEST_ASSERT_FALSE(s.vsync(t + 300)); // late now
  TEST_ASSERT_TRUE(s.vsync(t + kT));
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().late);
}

void test_a_request_waits_while_the_vsyncs_come_late(void)
{
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  s.request();
  TEST_ASSERT_FALSE(s.vsync(t + 400));      // late: not in this one
  TEST_ASSERT_FALSE(s.vsync(t + kT + 400)); // late by the same: not in this one either
  TEST_ASSERT_TRUE(s.vsync(t + 2 * kT));    // in time: now
  TEST_ASSERT_FALSE(s.vsync(t + 3 * kT));
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().restarts);
}

void test_a_late_vsync_restarts_at_the_next_one_in_time(void)
{
  // The driver may have restarted the transfer in the late interrupt.
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  TEST_ASSERT_FALSE(s.vsync(t + 400));
  TEST_ASSERT_TRUE(s.stats().pending);
  TEST_ASSERT_TRUE(s.vsync(t + kT));
  TEST_ASSERT_FALSE(s.vsync(t + 2 * kT));
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(1, st.late);
  TEST_ASSERT_UINT32_WITHIN(5, 400, st.worst_late_us);
  TEST_ASSERT_EQUAL_UINT32(1, st.restarts);
  TEST_ASSERT_EQUAL_UINT32(0, st.requests);
}

void test_several_late_in_a_row_are_one_restart(void)
{
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  TEST_ASSERT_FALSE(s.vsync(t + 500));
  TEST_ASSERT_FALSE(s.vsync(t + kT + 900));
  TEST_ASSERT_TRUE(s.vsync(t + 2 * kT));
  TEST_ASSERT_FALSE(s.vsync(t + 3 * kT));
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(2, st.late);
  TEST_ASSERT_UINT32_WITHIN(5, 900, st.worst_late_us);
  TEST_ASSERT_EQUAL_UINT32(1, st.restarts);
}

void test_a_little_late_is_neither_late_nor_in_time(void)
{
  // Between the two limits a restart of the driver is trusted, and none of
  // ours is done.
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  TEST_ASSERT_FALSE(s.vsync(t + 80));
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().late);
  TEST_ASSERT_FALSE(s.stats().pending);
  s.request();
  TEST_ASSERT_FALSE(s.vsync(t + kT + 80));
  TEST_ASSERT_TRUE(s.vsync(t + 2 * kT + 40));
}

void test_an_early_vsync_is_in_time(void)
{
  // With no refill in its way the interrupt comes a little before its
  // usual time.
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  s.request();
  TEST_ASSERT_TRUE(s.vsync(t - 240));
  // And one early interrupt does not move the usual time.
  TEST_ASSERT_FALSE(s.vsync(t + kT));
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().late);
}

void test_half_a_frame_late_is_not_early(void)
{
  // 12.7 ms late looks like 7.8 ms early: neither is the time for a restart.
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  s.request();
  TEST_ASSERT_FALSE(s.vsync(t + 12700));
  TEST_ASSERT_FALSE(s.vsync(t + kT + 12700));
  TEST_ASSERT_EQUAL_UINT32(2, s.stats().late);
  TEST_ASSERT_TRUE(s.vsync(t + 2 * kT));
}

void test_a_vsync_with_no_interrupt_is_late(void)
{
  // A whole frame late: the interrupt of the next VSYNC, at its time.
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  TEST_ASSERT_FALSE(s.vsync(t + kT)); // the one at t never came
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(1, st.skipped);
  TEST_ASSERT_EQUAL_UINT32(1, st.late);
  TEST_ASSERT_TRUE(s.vsync(t + 2 * kT));
}

void test_the_reference_does_not_follow_a_stretch_of_late_ones(void)
{
  // A second of interrupts 300 us late (a transfer over WiFi): the usual
  // time is still where it was.
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  for (int i = 0; i < 50; i++) {
    TEST_ASSERT_FALSE(s.vsync(t + 300));
    t += kT;
  }
  TEST_ASSERT_EQUAL_UINT32(50, s.stats().late);
  TEST_ASSERT_FALSE(s.vsync(t + 70)); // 70 us late is still not in time
  TEST_ASSERT_TRUE(s.vsync(t + kT));
}

void test_a_lost_reference_is_taken_anew(void)
{
  // Should every interrupt come far from the reference, it is not kept for
  // ever: nothing would be restarted again.
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s) + 3000;
  for (uint32_t i = 0; i < DispLcdSync::kLostFrames + DispLcdSync::kWarmFrames; i++) {
    TEST_ASSERT_FALSE(s.vsync(t));
    t += kT;
  }
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(1, st.ref_resets);
  TEST_ASSERT_EQUAL_UINT32(DispLcdSync::kLostFrames - 1, st.late);
  TEST_ASSERT_TRUE(st.pending);
  TEST_ASSERT_TRUE(s.vsync(t));
}

void test_a_frame_that_is_not_whole_microseconds(void)
{
  // 410001 clocks at 20 MHz: 20500.05 us a frame, for 10000 frames.
  DispLcdSync s(kFramePclk + 1, kPclkHz);
  for (int64_t i = 0; i < 10000; i++) {
    TEST_ASSERT_FALSE(s.vsync(kT0 + (i * 410001) / 20));
  }
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().late);
}

void test_frames_not_sent_whole_restart(void)
{
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  s.poll(0); // opens the window
  t = run(s, t, 100);
  for (int i = 0; i < 5; i++) { // five VSYNCs whose frame was cut short
    TEST_ASSERT_FALSE(s.vsync(t));
    t += kT;
  }
  s.poll(DispLcdSync::kWindowMs - 1);
  t = run(s, t, 1);
  s.poll(DispLcdSync::kWindowMs);
  TEST_ASSERT_TRUE(s.vsync(t));
  s.frameDone();
  t += kT;
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().mismatches);
  // The next window starts clean.
  t = run(s, t, 100);
  s.poll(2 * DispLcdSync::kWindowMs);
  TEST_ASSERT_FALSE(s.vsync(t));
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().mismatches);
}

void test_a_difference_of_two_is_read_skew(void)
{
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = warm(s);
  s.poll(0);
  t = run(s, t, 100);
  TEST_ASSERT_FALSE(s.vsync(t));
  TEST_ASSERT_FALSE(s.vsync(t + kT));
  s.poll(DispLcdSync::kWindowMs);
  TEST_ASSERT_FALSE(s.vsync(t + 2 * kT));
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().mismatches);
}

} // namespace

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_frames_in_time_restart_nothing);
  RUN_TEST(test_a_request_is_done_at_the_next_vsync_in_time_once);
  RUN_TEST(test_nothing_is_restarted_while_the_reference_is_found);
  RUN_TEST(test_the_reference_is_found_after_a_late_start);
  RUN_TEST(test_a_request_waits_while_the_vsyncs_come_late);
  RUN_TEST(test_a_late_vsync_restarts_at_the_next_one_in_time);
  RUN_TEST(test_several_late_in_a_row_are_one_restart);
  RUN_TEST(test_a_little_late_is_neither_late_nor_in_time);
  RUN_TEST(test_an_early_vsync_is_in_time);
  RUN_TEST(test_half_a_frame_late_is_not_early);
  RUN_TEST(test_a_vsync_with_no_interrupt_is_late);
  RUN_TEST(test_the_reference_does_not_follow_a_stretch_of_late_ones);
  RUN_TEST(test_a_lost_reference_is_taken_anew);
  RUN_TEST(test_a_frame_that_is_not_whole_microseconds);
  RUN_TEST(test_frames_not_sent_whole_restart);
  RUN_TEST(test_a_difference_of_two_is_read_skew);
  return UNITY_END();
}
