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
constexpr uint32_t kRefillPclk = 24 * 820; // bounce buffers of 24 lines
constexpr int64_t kGap         = 1971;     // as on the bench, picture in its place

// One frame from the VSYNC interrupt at t on: its end is handed over `gap`
// before the next VSYNC. Says what vsync() said.
bool frame(DispLcdSync &s, int64_t t, int64_t gap = kGap)
{
  const bool r = s.vsync(t);
  s.frameDone(t + kT - gap);
  return r;
}

// n frames in time from t (the first call at t), each sent whole, none of
// them restarting anything.
int64_t run(DispLcdSync &s, int64_t t, int n, int64_t gap = kGap)
{
  for (int i = 0; i < n; i++) {
    TEST_ASSERT_FALSE(frame(s, t, gap));
    t += kT;
  }
  return t;
}

// Past the frames in which the reference is found, the restart that ends
// them, and the group of frames that gives the gap its reference.
int64_t warm(DispLcdSync &s, int64_t t0 = kT0)
{
  int64_t t = run(s, t0, static_cast<int>(DispLcdSync::kWarmFrames) + 1);
  TEST_ASSERT_TRUE(frame(s, t));
  return run(s, t + kT, static_cast<int>(DispLcdSync::kGapFrames) + 5);
}

void test_frames_in_time_restart_once_at_the_start(void)
{
  // One restart when the reference has been found, so that what follows
  // starts from a picture known to be in its place; then nothing.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  s.poll(0);
  int64_t t = warm(s);
  run(s, t, 1000);
  s.poll(4000);
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(st.frames, st.done);
  TEST_ASSERT_EQUAL_UINT32(0, st.late);
  TEST_ASSERT_EQUAL_UINT32(1, st.restarts);
  TEST_ASSERT_EQUAL_UINT32(0, st.mismatches);
  TEST_ASSERT_EQUAL_UINT32(0, st.shifted);
  TEST_ASSERT_EQUAL_UINT32(0, st.hards);
  TEST_ASSERT_EQUAL_UINT32(kGap, st.gap_us);
  TEST_ASSERT_EQUAL_UINT32(kGap, st.gap_ref_us);
  TEST_ASSERT_FALSE(st.pending);
}

void test_a_request_is_done_at_the_next_vsync_in_time_once(void)
{
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  s.request();
  TEST_ASSERT_TRUE(s.stats().pending);
  TEST_ASSERT_TRUE(s.vsync(t));
  TEST_ASSERT_FALSE(s.vsync(t + kT));
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(1, st.requests);
  TEST_ASSERT_EQUAL_UINT32(2, st.restarts); // with the one of the start
  TEST_ASSERT_FALSE(st.pending);
}

void test_nothing_is_restarted_while_the_reference_is_found(void)
{
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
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
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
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
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  s.request();
  TEST_ASSERT_FALSE(s.vsync(t + 400));      // late: not in this one
  TEST_ASSERT_FALSE(s.vsync(t + kT + 400)); // late by the same: not in this one either
  TEST_ASSERT_TRUE(s.vsync(t + 2 * kT));    // in time: now
  TEST_ASSERT_FALSE(s.vsync(t + 3 * kT));
  TEST_ASSERT_EQUAL_UINT32(2, s.stats().restarts);
}

void test_a_late_vsync_restarts_at_the_next_one_in_time(void)
{
  // The driver may have restarted the transfer in the late interrupt.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  TEST_ASSERT_FALSE(s.vsync(t + 400));
  TEST_ASSERT_TRUE(s.stats().pending);
  TEST_ASSERT_TRUE(s.vsync(t + kT));
  TEST_ASSERT_FALSE(s.vsync(t + 2 * kT));
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(1, st.late);
  TEST_ASSERT_UINT32_WITHIN(5, 400, st.worst_late_us);
  TEST_ASSERT_EQUAL_UINT32(2, st.restarts);
  TEST_ASSERT_EQUAL_UINT32(0, st.requests);
}

void test_several_late_in_a_row_are_one_restart(void)
{
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  TEST_ASSERT_FALSE(s.vsync(t + 500));
  TEST_ASSERT_FALSE(s.vsync(t + kT + 900));
  TEST_ASSERT_TRUE(s.vsync(t + 2 * kT));
  TEST_ASSERT_FALSE(s.vsync(t + 3 * kT));
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(2, st.late);
  TEST_ASSERT_UINT32_WITHIN(5, 900, st.worst_late_us);
  TEST_ASSERT_EQUAL_UINT32(2, st.restarts);
}

void test_a_little_late_is_neither_late_nor_in_time(void)
{
  // Between the two limits a restart of the driver is trusted, and none of
  // ours is done.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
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
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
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
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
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
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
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
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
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
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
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
  DispLcdSync s(kFramePclk + 1, kPclkHz, kRefillPclk);
  for (int64_t i = 0; i < 10000; i++) {
    s.vsync(kT0 + (i * 410001) / 20);
  }
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().late);
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().restarts); // the one of the start
}

void test_frames_not_sent_whole_restart(void)
{
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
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
  TEST_ASSERT_TRUE(frame(s, t));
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
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  s.poll(0);
  t = run(s, t, 100);
  TEST_ASSERT_FALSE(s.vsync(t));
  TEST_ASSERT_FALSE(s.vsync(t + kT));
  s.poll(DispLcdSync::kWindowMs);
  TEST_ASSERT_FALSE(s.vsync(t + 2 * kT));
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().mismatches);
}

void test_a_wrong_gap_asks_for_a_restart(void)
{
  // The picture got shifted with no VSYNC seen late: the gap says so, a
  // restart in time puts it back, and that is all.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  int n     = 0;
  while (!frame(s, t, kGap - 9)) { // the least shift seen on the bench
    t += kT;
    TEST_ASSERT_LESS_THAN(2 * static_cast<int>(DispLcdSync::kGapFrames) + 2, ++n);
  }
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().shifted);
  TEST_ASSERT_EQUAL_UINT32(kGap - 9, s.stats().gap_us);
  t = run(s, t + kT, 200);
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(1, st.shifted);
  TEST_ASSERT_EQUAL_UINT32(2, st.restarts);
  TEST_ASSERT_EQUAL_UINT32(0, st.hards);
  TEST_ASSERT_EQUAL_UINT32(kGap, st.gap_us);
  TEST_ASSERT_FALSE(st.pending);
}

void test_the_gap_does_not_get_used_to_a_small_shift(void)
{
  // Shifted by 6 us: the refills, and the VSYNC interrupt that waits for
  // the last of them, all come 6 us later. The usual time of the interrupt
  // follows them; the grid of the gap does not.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  run(s, t, 300); // long enough for anything that follows to have followed
  t += 300 * kT;
  int n = 0;
  while (!frame(s, t + 6)) {
    t += kT;
    TEST_ASSERT_LESS_THAN(2 * static_cast<int>(DispLcdSync::kGapFrames) + 2, ++n);
  }
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().shifted);
  TEST_ASSERT_EQUAL_UINT32(kGap - 6, s.stats().gap_us);
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().late);
}

void test_slow_refills_are_not_a_shift(void)
{
  // A transfer over WiFi: most refills late, by any amount. The frames do
  // not agree on any other value, so nothing is said.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  for (int i = 0; i < 500; i++) {
    TEST_ASSERT_FALSE(frame(s, t, (i % 7) == 0 ? kGap : kGap - 40 - 13 * (i % 50)));
    t += kT;
  }
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().shifted);
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().restarts);
}

void test_fast_refills_are_not_a_shift_and_not_a_reference(void)
{
  // Seen on the bench with cache lines of 64 bytes: now and then a refill
  // finds its lines in the cache and the gap of that frame is 44 to 200 us
  // longer. The longest of a group was the gap then, and one such frame at
  // the start gave a wrong reference and a start from scratch a second later.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = kT0;
  for (int i = 0; i < static_cast<int>(DispLcdSync::kWarmFrames) + 1; i++) {
    TEST_ASSERT_FALSE(frame(s, t, (i % 11) == 3 ? kGap + 47 + 30 * (i % 6) : kGap));
    t += kT;
  }
  TEST_ASSERT_TRUE(frame(s, t)); // the restart that ends the search
  t += kT;
  for (int i = 0; i < 600; i++) {
    TEST_ASSERT_FALSE(frame(s, t, (i % 9) == 2 ? kGap + 44 + 20 * (i % 8) : kGap));
    t += kT;
  }
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(0, st.shifted);
  TEST_ASSERT_EQUAL_UINT32(kGap, st.gap_ref_us);
  TEST_ASSERT_EQUAL_UINT32(kGap, st.gap_us);
  TEST_ASSERT_EQUAL_UINT32(1, st.restarts);
}

void test_a_group_that_does_not_agree_says_nothing(void)
{
  // Shifted, but under such a load that no value is agreed on: nothing is
  // done until the frames agree again, and then it is seen.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  for (int i = 0; i < 100; i++) {
    TEST_ASSERT_FALSE(frame(s, t, kGap + 600 - 17 * (i % 23)));
    t += kT;
  }
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().shifted);
  int n = 0;
  while (!frame(s, t, kGap + 600)) {
    t += kT;
    TEST_ASSERT_LESS_THAN(2 * static_cast<int>(DispLcdSync::kGapFrames) + 2, ++n);
  }
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().shifted);
}

void test_the_reference_waits_for_frames_that_agree(void)
{
  // A start so busy that the frames do not agree: no reference yet.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = kT0;
  for (int i = 0; i < 60; i++) {
    TEST_ASSERT_FALSE(frame(s, t, kGap - 9 * (i % 19)));
    t += kT;
  }
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().gap_ref_us);
  run(s, t, 2 * static_cast<int>(DispLcdSync::kGapFrames));
  TEST_ASSERT_EQUAL_UINT32(kGap, s.stats().gap_ref_us);
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().shifted);
}

void test_a_gap_that_stays_wrong_starts_from_scratch(void)
{
  // Restarts done in time and the gap still wrong: the refills are out of
  // step with the DMA (seen as 2955 us on the bench), which no restart of
  // the driver mends.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  bool hard = false;
  int n     = 0;
  while (!hard) {
    s.vsync(t);
    hard = s.frameDone(t + kT - (kGap + 984));
    t += kT;
    TEST_ASSERT_LESS_THAN(300, ++n);
  }
  TEST_ASSERT_EQUAL_UINT32(DispLcdSync::kHardWindows, s.stats().shifted);
  s.hardRestarted();
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().hards);
  TEST_ASSERT_FALSE(s.stats().pending);
  // The frames are at another time now; the reference is found again, and
  // the gap with it.
  t = warm(s, t + 7000);
  TEST_ASSERT_EQUAL_UINT32(kGap, s.stats().gap_ref_us);
  for (int i = 0; i < 500; i++) {
    TEST_ASSERT_FALSE(s.vsync(t));
    TEST_ASSERT_FALSE(s.frameDone(t + kT - kGap));
    t += kT;
  }
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(DispLcdSync::kHardWindows, st.shifted);
  TEST_ASSERT_EQUAL_UINT32(1, st.hards);
  TEST_ASSERT_EQUAL_UINT32(0, st.ref_resets);
}

void test_a_restart_that_waits_too_long_starts_from_scratch(void)
{
  // With the picture shifted every VSYNC interrupt may come late (a refill
  // is in its way): the restart would wait for ever. Seen on the bench.
  // Here the gap itself says nothing (it would ask for the same sooner).
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t               = warm(s);
  const uint32_t restarts = s.stats().restarts;
  for (uint32_t i = 0; i + 1 < DispLcdSync::kStuckFrames; i++) {
    TEST_ASSERT_FALSE(s.vsync(t + 300));
    TEST_ASSERT_FALSE(s.frameDone(t + kT - kGap));
    t += kT;
  }
  TEST_ASSERT_FALSE(s.vsync(t + 300));
  TEST_ASSERT_TRUE(s.frameDone(t + kT - kGap));
  TEST_ASSERT_EQUAL_UINT32(restarts, s.stats().restarts);
  // Asked for once: not again at once if it is not done (net off).
  TEST_ASSERT_FALSE(s.vsync(t + kT + 300));
  TEST_ASSERT_FALSE(s.frameDone(t + 2 * kT - kGap));
}

void test_a_second_of_late_vsyncs_does_not_start_from_scratch(void)
{
  // A screenshot: a second with half of the interrupts late.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  for (int i = 0; i < 60; i++) {
    s.vsync(t + ((i % 2) ? 500 : 0));
    TEST_ASSERT_FALSE(s.frameDone(t + kT - kGap));
    t += kT;
  }
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().hards);
}

void test_a_start_that_was_wrong_is_found_by_the_restart_in_time(void)
{
  // The gap was learned from a picture that was not in its place after all
  // (shifted in the first half second). The restart that ends the search of
  // the reference puts it in its place, the gap changes, a second restart
  // changes nothing, and the transfer is started from scratch: the gap is
  // learned again.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = run(s, kT0, static_cast<int>(DispLcdSync::kWarmFrames) + 1, kGap - 26);
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().shifted);
  TEST_ASSERT_TRUE(frame(s, t));
  t += kT;
  bool hard = false;
  int n     = 0;
  while (!hard) {
    s.vsync(t);
    hard = s.frameDone(t + kT - kGap);
    t += kT;
    TEST_ASSERT_LESS_THAN(200, ++n);
  }
  TEST_ASSERT_EQUAL_UINT32(DispLcdSync::kHardWindows, s.stats().shifted);
  s.hardRestarted();
  t = warm(s, t + 3333);
  run(s, t, 300);
  TEST_ASSERT_EQUAL_UINT32(DispLcdSync::kHardWindows, s.stats().shifted);
  TEST_ASSERT_EQUAL_UINT32(1, s.stats().hards);
}

void test_a_busy_start_does_not_fool_the_reference(void)
{
  // Seen on the bench: the first groups of frames after power-up come out
  // 16 and 13 us short, with the refills slowed down by the first screen.
  // The longest one is the reference, and nothing is started from scratch.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  const int w = static_cast<int>(DispLcdSync::kGapFrames);
  int64_t t   = run(s, kT0, w + 1, kGap - 16);
  t           = run(s, t, w, kGap - 13);
  t           = run(s, t, 2 * w, kGap - 7);
  t           = run(s, t, static_cast<int>(DispLcdSync::kWarmFrames) - 4 * w, kGap);
  TEST_ASSERT_TRUE(frame(s, t)); // the restart that ends the search
  run(s, t + kT, 300);
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(0, st.shifted);
  TEST_ASSERT_EQUAL_UINT32(kGap, st.gap_ref_us);
  TEST_ASSERT_EQUAL_UINT32(1, st.restarts);
  TEST_ASSERT_FALSE(s.frameDone(t + 301 * kT - kGap));
}

void test_the_reference_stops_going_up(void)
{
  // After the first seconds a longer gap is a shift like any other.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  t         = run(s, t, 100);
  for (uint32_t i = 0; i < 2 * DispLcdSync::kGapFrames + 2; i++) {
    frame(s, t, kGap + 9);
    t += kT;
  }
  TEST_ASSERT_GREATER_THAN_UINT32(0, s.stats().shifted);
  TEST_ASSERT_EQUAL_UINT32(kGap, s.stats().gap_ref_us);
}

void test_the_gap_is_watched_while_the_reference_is_found(void)
{
  // Shifted again right after a start from scratch (whatever shifted it
  // still goes on): no four seconds of waiting.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = run(s, kT0, static_cast<int>(DispLcdSync::kGapFrames) + 3);
  bool hard = false;
  int n     = 0;
  while (!hard) {
    TEST_ASSERT_FALSE(s.vsync(t)); // no restart of the driver meanwhile
    hard = s.frameDone(t + kT - (kGap + 620));
    t += kT;
    ++n;
  }
  TEST_ASSERT_LESS_THAN(3 * static_cast<int>(DispLcdSync::kGapFrames), n);
  TEST_ASSERT_LESS_THAN(static_cast<int>(DispLcdSync::kWarmFrames), n);
}

void test_a_lost_reference_keeps_the_gap(void)
{
  // The usual time of the interrupt is taken anew; the grid of the gap has
  // nothing to do with it.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  int64_t t = warm(s);
  for (uint32_t i = 0; i < DispLcdSync::kLostFrames + DispLcdSync::kWarmFrames + 60; i++) {
    s.vsync(t + 3000);
    s.frameDone(t + kT - kGap);
    t += kT;
  }
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(1, st.ref_resets);
  TEST_ASSERT_EQUAL_UINT32(0, st.shifted);
  TEST_ASSERT_EQUAL_UINT32(kGap, st.gap_ref_us);
  TEST_ASSERT_EQUAL_UINT32(kGap, st.gap_us);
}

void test_without_bounce_buffers_the_gap_is_not_measured(void)
{
  DispLcdSync s(kFramePclk, kPclkHz);
  int64_t t = kT0;
  for (int i = 0; i < 1000; i++) {
    s.vsync(t);
    TEST_ASSERT_FALSE(s.frameDone(t + 3000 + 17 * (i % 90)));
    t += kT;
  }
  const DispLcdSync::Stats st = s.stats();
  TEST_ASSERT_EQUAL_UINT32(0, st.shifted);
  TEST_ASSERT_EQUAL_UINT32(0, st.gap_us);
  TEST_ASSERT_EQUAL_UINT32(1, st.restarts);
}

void test_bounce_buffers_of_another_size(void)
{
  // The panel got 16 lines instead of 24: two refills are 1312 us.
  DispLcdSync s(kFramePclk, kPclkHz, kRefillPclk);
  s.setRefill(16 * 820);
  int64_t t = run(s, kT0, static_cast<int>(DispLcdSync::kWarmFrames) + 1, 1315);
  TEST_ASSERT_TRUE(frame(s, t, 1315));
  run(s, t + kT, 300, 1315);
  TEST_ASSERT_EQUAL_UINT32(1315, s.stats().gap_ref_us);
  TEST_ASSERT_EQUAL_UINT32(0, s.stats().shifted);
}

} // namespace

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_frames_in_time_restart_once_at_the_start);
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
  RUN_TEST(test_a_wrong_gap_asks_for_a_restart);
  RUN_TEST(test_the_gap_does_not_get_used_to_a_small_shift);
  RUN_TEST(test_slow_refills_are_not_a_shift);
  RUN_TEST(test_fast_refills_are_not_a_shift_and_not_a_reference);
  RUN_TEST(test_a_group_that_does_not_agree_says_nothing);
  RUN_TEST(test_the_reference_waits_for_frames_that_agree);
  RUN_TEST(test_a_gap_that_stays_wrong_starts_from_scratch);
  RUN_TEST(test_a_restart_that_waits_too_long_starts_from_scratch);
  RUN_TEST(test_a_second_of_late_vsyncs_does_not_start_from_scratch);
  RUN_TEST(test_a_start_that_was_wrong_is_found_by_the_restart_in_time);
  RUN_TEST(test_a_busy_start_does_not_fool_the_reference);
  RUN_TEST(test_the_reference_stops_going_up);
  RUN_TEST(test_the_gap_is_watched_while_the_reference_is_found);
  RUN_TEST(test_a_lost_reference_keeps_the_gap);
  RUN_TEST(test_without_bounce_buffers_the_gap_is_not_measured);
  RUN_TEST(test_bounce_buffers_of_another_size);
  return UNITY_END();
}
