// Whether the link with the motherBoard is alive, seen from the display
// (stage D1 of the display, disp_link_watch of incunest_dc_display_logic).
#include <unity.h>

#include "disp_link_watch.h"
#include "protocol.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

// Polls every 50 ms from `from` to `to` (inclusive), as the link task does.
void pollEvery50(DispLinkWatch &w, uint32_t from, uint32_t to)
{
  for (uint32_t t = from;; t += 50) {
    w.poll(t);
    if (t == to) {
      break;
    }
  }
}

} // namespace

void test_timeout_after_the_board_was_seen(void)
{
  TEST_ASSERT_EQUAL_UINT32(PROTO_BOARD_LINK_TIMEOUT_MS, DispLinkWatch::kTimeoutMs);
  DispLinkWatch w;
  w.start(0);
  pollEvery50(w, 0, 1000);
  w.line(1000);
  TEST_ASSERT_TRUE(w.seen());
  TEST_ASSERT_TRUE(w.alive(1000));
  pollEvery50(w, 1000, 5950);
  TEST_ASSERT_TRUE(w.alive(5950));
  TEST_ASSERT_FALSE(w.lost(5950));
  TEST_ASSERT_EQUAL_UINT32(4950, w.silence_ms(5950));
  pollEvery50(w, 5950, 6000);
  TEST_ASSERT_FALSE(w.alive(6000));
  TEST_ASSERT_TRUE(w.lost(6000)); // seen before: no boot grace
  // A line brings it back.
  w.line(7000);
  w.poll(7000);
  TEST_ASSERT_TRUE(w.alive(7000));
  TEST_ASSERT_FALSE(w.lost(7000));
  TEST_ASSERT_EQUAL_UINT32(0, w.silence_ms(7000));
}

void test_boot_grace_before_the_board_is_seen(void)
{
  DispLinkWatch w;
  TEST_ASSERT_FALSE(w.lost(0)); // not started
  w.start(100);
  TEST_ASSERT_FALSE(w.seen());
  pollEvery50(w, 100, 100 + DispLinkWatch::kBootGraceMs - 50);
  TEST_ASSERT_FALSE(w.alive(100 + DispLinkWatch::kBootGraceMs - 50));
  TEST_ASSERT_FALSE(w.lost(100 + DispLinkWatch::kBootGraceMs - 50));
  w.poll(100 + DispLinkWatch::kBootGraceMs);
  TEST_ASSERT_TRUE(w.lost(100 + DispLinkWatch::kBootGraceMs));
  // The board arrives late: alive, and the plain timeout applies from now on.
  w.line(20000);
  w.poll(20000);
  TEST_ASSERT_FALSE(w.lost(20000));
  pollEvery50(w, 20000, 25000);
  TEST_ASSERT_TRUE(w.lost(25000));
}

void test_board_seen_inside_the_grace_then_silent(void)
{
  DispLinkWatch w;
  w.start(0);
  w.line(200);
  pollEvery50(w, 0, 5200);
  // Lost at 5.2 s, well inside the 15 s of grace: the grace only covers a
  // board never heard.
  TEST_ASSERT_TRUE(w.lost(5200));
}

void test_deaf_gap_is_not_counted(void)
{
  DispLinkWatch w;
  w.start(0);
  pollEvery50(w, 0, 10000);
  w.line(10000);
  w.poll(10100);
  // The link task does not run for 4 s. Of the gap, what exceeds kDeafGapMs
  // (3 s) is excused; 1.1 s of silence remain.
  w.poll(14100);
  TEST_ASSERT_EQUAL_UINT32(1100, w.silence_ms(14100));
  TEST_ASSERT_TRUE(w.alive(14100));
  // Without lines the link is lost 3 s later than the plain timeout.
  pollEvery50(w, 14100, 17950);
  TEST_ASSERT_FALSE(w.lost(17950));
  w.poll(18000);
  TEST_ASSERT_TRUE(w.lost(18000));

  // Lines read right after the gap: no excuse makes the line time pass now.
  DispLinkWatch v;
  v.start(0);
  v.line(0);
  v.poll(0);
  v.line(3000); // read after the task woke up, then polled
  v.poll(3000);
  TEST_ASSERT_EQUAL_UINT32(0, v.silence_ms(3000));
  TEST_ASSERT_TRUE(v.alive(3000));

  // A gap of exactly kDeafGapMs is a normal loop: nothing excused.
  DispLinkWatch u;
  u.start(0);
  u.line(0);
  for (uint32_t t = 0; t <= 5000; t += DispLinkWatch::kDeafGapMs) {
    u.poll(t);
  }
  TEST_ASSERT_TRUE(u.lost(5000));
}

void test_slow_caller_still_sees_the_loss(void)
{
  // A caller that polls only every 2 s (wrong, but possible) still gets the
  // link lost, late: 1 s of each 2 is excused.
  DispLinkWatch w;
  w.start(0);
  w.line(0);
  uint32_t t = 0;
  while (!w.lost(t) && t < 60000) {
    t += 2000;
    w.poll(t);
  }
  TEST_ASSERT_TRUE(w.lost(t));
  TEST_ASSERT_EQUAL_UINT32(10000, t);
}

void test_wrap_of_the_counter(void)
{
  DispLinkWatch w;
  const uint32_t t0 = 0xFFFFF000u; // 4096 ms before the wrap
  w.start(t0);
  w.line(t0);
  pollEvery50(w, t0, t0 + 4950); // across the wrap
  TEST_ASSERT_TRUE(w.alive(t0 + 4950));
  TEST_ASSERT_FALSE(w.lost(t0 + 4950));
  pollEvery50(w, t0 + 4950, t0 + 5000);
  TEST_ASSERT_TRUE(w.lost(t0 + 5000));

  // Boot grace across the wrap.
  DispLinkWatch g;
  g.start(t0);
  pollEvery50(g, t0, t0 + DispLinkWatch::kBootGraceMs - 50);
  TEST_ASSERT_FALSE(g.lost(t0 + DispLinkWatch::kBootGraceMs - 50));
  g.poll(t0 + DispLinkWatch::kBootGraceMs);
  TEST_ASSERT_TRUE(g.lost(t0 + DispLinkWatch::kBootGraceMs));
}

void test_weeks_of_silence_stay_lost(void)
{
  // Past 2^31 ms a plain signed difference would turn the silence negative,
  // and the link would look alive again.
  DispLinkWatch w;
  w.start(0);
  w.line(0);
  uint32_t t        = 0;
  bool always_lost  = true;
  const uint32_t end = 30u * 24u * 3600u * 1000u; // 30 days
  for (t = 1000; t < end; t += 1000) {
    w.poll(t);
    if (t >= 5000 && !w.lost(t)) {
      always_lost = false;
    }
  }
  TEST_ASSERT_TRUE(always_lost);
  TEST_ASSERT_FALSE(w.alive(t));
  // And a board never seen stays lost after the grace too.
  DispLinkWatch n;
  n.start(0);
  bool never_alive = true;
  for (t = 1000; t < end; t += 1000) {
    n.poll(t);
    if (t >= DispLinkWatch::kBootGraceMs && !n.lost(t)) {
      never_alive = false;
    }
  }
  TEST_ASSERT_TRUE(never_alive);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_timeout_after_the_board_was_seen);
  RUN_TEST(test_boot_grace_before_the_board_is_seen);
  RUN_TEST(test_board_seen_inside_the_grace_then_silent);
  RUN_TEST(test_deaf_gap_is_not_counted);
  RUN_TEST(test_slow_caller_still_sees_the_loss);
  RUN_TEST(test_wrap_of_the_counter);
  RUN_TEST(test_weeks_of_silence_stay_lost);
  return UNITY_END();
}
