// What the display feeds its 24 h trend with (stage D7, disp_trend_feed of
// incunest_dc_display_logic): the sample out of CTRL,TEL and CTRL,STATE, the
// alarm marks out of the alarm mask, and the emptying when the baby changes.
#include <unity.h>

#include "disp_trend_feed.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

DispTel tel(float air, float skin, int hum)
{
  DispTel t    = {};
  t.air_valid  = true;
  t.air_c      = air;
  t.skin_valid = true;
  t.skin_c     = skin;
  t.hum_valid  = true;
  t.hum_pct    = hum;
  return t;
}

DispState state(int actuation, int mode)
{
  DispState s        = {};
  s.actuation        = actuation;
  s.controlMode      = mode;
  s.airSetpoint      = 34.5;
  s.skinSetpoint     = 36.5;
  s.humiditySetpoint = 60.0;
  return s;
}

void test_nothing_current_is_all_no_data(void)
{
  const TrendSample s = dispTrendSample(false, tel(33.1f, 36.4f, 55), false, state(3, 1));
  for (int i = 0; i < TREND_SERIES; i++) {
    TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[i]);
  }
}

void test_measurements_in_tenths_when_current_and_valid(void)
{
  DispTel t    = tel(33.14f, 36.46f, 55);
  t.skin_valid = false; // probe not connected
  const TrendSample s = dispTrendSample(true, t, false, state(0, 1));
  TEST_ASSERT_EQUAL(331, s.v[TREND_AIR]);
  TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[TREND_SKIN]);
  TEST_ASSERT_EQUAL(550, s.v[TREND_HUM]);
  TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[TREND_SP_AIR]);
}

void test_set_points_only_of_what_is_under_control(void)
{
  // Everything off: no set point is drawn.
  TrendSample s = dispTrendSample(true, tel(30, 30, 50), true, state(0, 1));
  TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[TREND_SP_AIR]);
  TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[TREND_SP_SKIN]);
  TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[TREND_SP_HUM]);
  // Temperature by air.
  s = dispTrendSample(true, tel(30, 30, 50), true, state(1, 1));
  TEST_ASSERT_EQUAL(345, s.v[TREND_SP_AIR]);
  TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[TREND_SP_SKIN]);
  TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[TREND_SP_HUM]);
  // Temperature by skin.
  s = dispTrendSample(true, tel(30, 30, 50), true, state(1, 0));
  TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[TREND_SP_AIR]);
  TEST_ASSERT_EQUAL(365, s.v[TREND_SP_SKIN]);
  // Humidity only.
  s = dispTrendSample(true, tel(30, 30, 50), true, state(2, 1));
  TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[TREND_SP_AIR]);
  TEST_ASSERT_EQUAL(600, s.v[TREND_SP_HUM]);
  // Both.
  s = dispTrendSample(true, tel(30, 30, 50), true, state(3, 1));
  TEST_ASSERT_EQUAL(345, s.v[TREND_SP_AIR]);
  TEST_ASSERT_EQUAL(600, s.v[TREND_SP_HUM]);
}

void test_set_points_without_telemetry(void)
{
  // The state is current and the telemetry is not: set points, no readings.
  const TrendSample s = dispTrendSample(false, tel(30, 30, 50), true, state(3, 1));
  TEST_ASSERT_EQUAL(TREND_NO_DATA, s.v[TREND_AIR]);
  TEST_ASSERT_EQUAL(345, s.v[TREND_SP_AIR]);
}

void test_an_alarm_present_at_the_first_state_is_a_raised_mark(void)
{
  DispTrendFeed f;
  DispTrendEdge e[32];
  TEST_ASSERT_EQUAL(1, f.alarmEdges(true, 1u << 5, e, 32));
  TEST_ASSERT_EQUAL(5, e[0].id);
  TEST_ASSERT_TRUE(e[0].raised);
  // The same mask again: nothing new.
  TEST_ASSERT_EQUAL(0, f.alarmEdges(true, 1u << 5, e, 32));
}

void test_raised_and_cleared_in_one_change_by_id(void)
{
  DispTrendFeed f;
  DispTrendEdge e[32];
  f.alarmEdges(true, (1u << 5) | (1u << 9), e, 32);
  // 5 goes, 12 comes, 9 stays.
  TEST_ASSERT_EQUAL(2, f.alarmEdges(true, (1u << 9) | (1u << 12), e, 32));
  TEST_ASSERT_EQUAL(5, e[0].id);
  TEST_ASSERT_FALSE(e[0].raised);
  TEST_ASSERT_EQUAL(12, e[1].id);
  TEST_ASSERT_TRUE(e[1].raised);
}

void test_a_state_that_is_not_current_marks_nothing_and_keeps_the_mask(void)
{
  DispTrendFeed f;
  DispTrendEdge e[32];
  f.alarmEdges(true, 1u << 5, e, 32);
  // Link lost: the last mask of the snapshot is old and says nothing.
  TEST_ASSERT_EQUAL(0, f.alarmEdges(false, 0, e, 32));
  // Back with the alarm gone: cleared now.
  TEST_ASSERT_EQUAL(1, f.alarmEdges(true, 0, e, 32));
  TEST_ASSERT_EQUAL(5, e[0].id);
  TEST_ASSERT_FALSE(e[0].raised);
}

void test_no_more_marks_than_room(void)
{
  DispTrendFeed f;
  DispTrendEdge e[2];
  TEST_ASSERT_EQUAL(2, f.alarmEdges(true, 0x0000FFFEu, e, 2));
  TEST_ASSERT_EQUAL(1, e[0].id);
  TEST_ASSERT_EQUAL(2, e[1].id);
  // The mask was taken whole: the ones without room are not repeated.
  TEST_ASSERT_EQUAL(0, f.alarmEdges(true, 0x0000FFFEu, e, 2));
}

void test_a_baby_in_charge_in_the_first_state_is_not_a_change(void)
{
  // The display restarted in the middle of a therapy.
  DispTrendFeed f;
  TEST_ASSERT_FALSE(f.babyChanged(false, 7)); // not current: says nothing
  TEST_ASSERT_FALSE(f.babyChanged(true, 7));
  TEST_ASSERT_FALSE(f.babyChanged(true, 7));
  TEST_ASSERT_TRUE(f.babyChanged(true, 9)); // and it is remembered
}

void test_the_first_baby_after_nobody_empties_the_warm_up(void)
{
  DispTrendFeed f;
  TEST_ASSERT_FALSE(f.babyChanged(true, 0));
  TEST_ASSERT_FALSE(f.babyChanged(true, 0));
  TEST_ASSERT_TRUE(f.babyChanged(true, 7));
  TEST_ASSERT_FALSE(f.babyChanged(true, 7));
}

void test_the_same_baby_back_in_charge_keeps_the_trend(void)
{
  DispTrendFeed f;
  f.babyChanged(true, 0);
  TEST_ASSERT_TRUE(f.babyChanged(true, 7));
  // The last therapy stops: nobody in charge. Nothing is emptied.
  TEST_ASSERT_FALSE(f.babyChanged(true, 0));
  TEST_ASSERT_FALSE(f.babyChanged(true, 0));
  // Out with the mother and back.
  TEST_ASSERT_FALSE(f.babyChanged(true, 7));
  TEST_ASSERT_FALSE(f.babyChanged(true, 0));
  TEST_ASSERT_FALSE(f.babyChanged(true, 7));
}

void test_another_baby_empties_also_after_a_pause(void)
{
  DispTrendFeed f;
  f.babyChanged(true, 7);
  TEST_ASSERT_TRUE(f.babyChanged(true, 9));  // straight to another baby
  TEST_ASSERT_FALSE(f.babyChanged(true, 0)); // discharged: stays until the next
  TEST_ASSERT_TRUE(f.babyChanged(true, 7));  // the next one, even one known before
  TEST_ASSERT_FALSE(f.babyChanged(true, 0));
  TEST_ASSERT_TRUE(f.babyChanged(true, 9));
}

void test_a_board_restart_with_the_same_baby_keeps_the_trend(void)
{
  DispTrendFeed f;
  f.babyChanged(true, 7);
  // Link down while the board restarts: the old state says nothing.
  TEST_ASSERT_FALSE(f.babyChanged(false, 0));
  TEST_ASSERT_FALSE(f.babyChanged(true, 7));
  // Had it come back with another baby, the trend would be emptied.
  TEST_ASSERT_FALSE(f.babyChanged(false, 0));
  TEST_ASSERT_TRUE(f.babyChanged(true, 8));
}

} // namespace

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_nothing_current_is_all_no_data);
  RUN_TEST(test_measurements_in_tenths_when_current_and_valid);
  RUN_TEST(test_set_points_only_of_what_is_under_control);
  RUN_TEST(test_set_points_without_telemetry);
  RUN_TEST(test_an_alarm_present_at_the_first_state_is_a_raised_mark);
  RUN_TEST(test_raised_and_cleared_in_one_change_by_id);
  RUN_TEST(test_a_state_that_is_not_current_marks_nothing_and_keeps_the_mask);
  RUN_TEST(test_no_more_marks_than_room);
  RUN_TEST(test_a_baby_in_charge_in_the_first_state_is_not_a_change);
  RUN_TEST(test_the_first_baby_after_nobody_empties_the_warm_up);
  RUN_TEST(test_the_same_baby_back_in_charge_keeps_the_trend);
  RUN_TEST(test_another_baby_empties_also_after_a_pause);
  RUN_TEST(test_a_board_restart_with_the_same_baby_keeps_the_trend);
  return UNITY_END();
}
