// The display's own audible signal when the link with the motherBoard is lost
// (stage D1 of the display, disp_link_buzzer of incunest_dc_display_logic).
#include <unity.h>

#include "alarm_audio_pattern.h"
#include "alarm_ids.h"
#include "disp_link_buzzer.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

bool medium(uint32_t elapsed)
{
  return alarm_audio_pulse_on(elapsed % alarm_audio_burst_period_ms(ALARM_PRIORITY_MEDIUM),
                              ALARM_PRIORITY_MEDIUM);
}

// The buzzer follows the MEDIUM pattern from `since` over [from, to).
void expectPattern(DispLinkBuzzer &b, uint32_t since, uint32_t from, uint32_t to)
{
  for (uint32_t t = from; t != to; t += 10) {
    b.update(true, t);
    TEST_ASSERT_EQUAL_MESSAGE(medium(t - since), b.on(t), "not the MEDIUM pattern");
  }
}

} // namespace

void test_silent_while_the_link_is_alive(void)
{
  DispLinkBuzzer b;
  for (uint32_t t = 0; t < 60000; t += 10) {
    b.update(false, t);
    TEST_ASSERT_FALSE(b.on(t));
  }
}

void test_medium_pattern_from_the_loss(void)
{
  DispLinkBuzzer b;
  b.update(false, 0);
  b.update(true, 1000);
  // The first pulse at once, three pulses in the burst, a burst every 25 s.
  TEST_ASSERT_TRUE(b.on(1000));
  expectPattern(b, 1000, 1000, 1000 + 2 * ALARM_BURST_PERIOD_MS_MEDIUM);
  int edges   = 0;
  bool before = false;
  for (uint32_t t = 1000; t < 1000 + ALARM_BURST_PERIOD_MS_MEDIUM; t += 10) {
    const bool now = b.on(t);
    edges += (now && !before);
    before = now;
  }
  TEST_ASSERT_EQUAL_INT(ALARM_BURST_PULSES_MEDIUM, edges);
}

void test_pattern_restarts_on_a_new_loss(void)
{
  DispLinkBuzzer b;
  b.update(true, 0);
  expectPattern(b, 0, 0, 12340);
  b.update(false, 12340);
  TEST_ASSERT_FALSE(b.on(12340));
  // Lost again: from the beginning of a burst, not where the old one was.
  b.update(true, 20000);
  TEST_ASSERT_TRUE(b.on(20000));
  expectPattern(b, 20000, 20000, 50000);
}

void test_pause_ends_by_itself(void)
{
  TEST_ASSERT_EQUAL_UINT32(600000u, DispLinkBuzzer::kPauseMs);
  DispLinkBuzzer b;
  b.update(true, 0);
  b.pause(3000);
  TEST_ASSERT_TRUE(b.paused(3000));
  TEST_ASSERT_EQUAL_UINT32(DispLinkBuzzer::kPauseMs, b.pause_left_ms(3000));
  for (uint32_t t = 3000; t < 3000 + DispLinkBuzzer::kPauseMs; t += 50) {
    b.update(true, t);
    TEST_ASSERT_FALSE(b.on(t));
  }
  TEST_ASSERT_EQUAL_UINT32(50, b.pause_left_ms(3000 + DispLinkBuzzer::kPauseMs - 50));
  // Over: not paused, and the burst starts again from its beginning.
  const uint32_t end = 3000 + DispLinkBuzzer::kPauseMs;
  TEST_ASSERT_FALSE(b.paused(end));
  TEST_ASSERT_EQUAL_UINT32(0, b.pause_left_ms(end));
  b.update(true, end);
  TEST_ASSERT_TRUE(b.on(end));
  expectPattern(b, end, end, end + ALARM_BURST_PERIOD_MS_MEDIUM);
}

void test_pause_ends_when_the_link_returns(void)
{
  DispLinkBuzzer b;
  b.update(true, 0);
  b.pause(1000);
  b.update(true, 2000);
  TEST_ASSERT_TRUE(b.paused(2000));
  b.update(false, 3000);
  TEST_ASSERT_FALSE(b.paused(3000));
  TEST_ASSERT_EQUAL_UINT32(0, b.pause_left_ms(3000));
  // The next loss sounds at once: the old pause does not carry over.
  b.update(true, 4000);
  TEST_ASSERT_FALSE(b.paused(4000));
  TEST_ASSERT_TRUE(b.on(4000));
}

void test_pause_ignored_while_not_lost(void)
{
  DispLinkBuzzer b;
  b.pause(0);
  TEST_ASSERT_FALSE(b.paused(0));
  b.update(false, 100);
  b.pause(100);
  TEST_ASSERT_FALSE(b.paused(100));
  b.update(true, 200);
  TEST_ASSERT_FALSE(b.paused(200));
  TEST_ASSERT_TRUE(b.on(200));
}

void test_pause_again_renews_it(void)
{
  DispLinkBuzzer b;
  b.update(true, 0);
  b.pause(0);
  b.update(true, 500000);
  b.pause(500000);
  TEST_ASSERT_EQUAL_UINT32(DispLinkBuzzer::kPauseMs, b.pause_left_ms(500000));
  b.update(true, 700000);
  TEST_ASSERT_TRUE(b.paused(700000));
  TEST_ASSERT_FALSE(b.on(700000));
}

void test_wrap_of_the_counter(void)
{
  DispLinkBuzzer b;
  const uint32_t t0 = 0xFFFFFF00u;
  b.update(true, t0);
  expectPattern(b, t0, t0, t0 + 30000u);
  b.pause(t0 + 30000u);
  TEST_ASSERT_TRUE(b.paused(t0 + 30000u + DispLinkBuzzer::kPauseMs - 1));
  TEST_ASSERT_FALSE(b.paused(t0 + 30000u + DispLinkBuzzer::kPauseMs));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_silent_while_the_link_is_alive);
  RUN_TEST(test_medium_pattern_from_the_loss);
  RUN_TEST(test_pattern_restarts_on_a_new_loss);
  RUN_TEST(test_pause_ends_by_itself);
  RUN_TEST(test_pause_ends_when_the_link_returns);
  RUN_TEST(test_pause_ignored_while_not_lost);
  RUN_TEST(test_pause_again_renews_it);
  RUN_TEST(test_wrap_of_the_counter);
  return UNITY_END();
}
