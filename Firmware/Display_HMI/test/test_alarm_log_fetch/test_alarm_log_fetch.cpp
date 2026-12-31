#include <unity.h>

#include "ui/alarm_log_fetch.h"

void setUp(void) {}
void tearDown(void) {}

void test_answer_in_time_is_read(void) {
  AlarmLogFetch f;
  alarm_log_asked(&f, 1000);
  TEST_ASSERT_TRUE(alarm_log_tick(&f, 1500) == AlarmLogAction::None);
  TEST_ASSERT_TRUE(f.state == AlarmLogState::Reading);
  alarm_log_received(&f);
  TEST_ASSERT_TRUE(f.state == AlarmLogState::Read);
  TEST_ASSERT_TRUE(alarm_log_tick(&f, 60000) == AlarmLogAction::None);
  TEST_ASSERT_TRUE(f.state == AlarmLogState::Read);
}

void test_no_answer_asks_once_more_then_fails(void) {
  AlarmLogFetch f;
  alarm_log_asked(&f, 0);
  TEST_ASSERT_TRUE(alarm_log_tick(&f, 1999) == AlarmLogAction::None);
  TEST_ASSERT_TRUE(alarm_log_tick(&f, 2000) == AlarmLogAction::AskAgain);
  TEST_ASSERT_TRUE(alarm_log_tick(&f, 3999) == AlarmLogAction::None);
  TEST_ASSERT_TRUE(f.state == AlarmLogState::Reading);
  TEST_ASSERT_TRUE(alarm_log_tick(&f, 4000) == AlarmLogAction::GiveUp);
  // Nunca "Read": la pantalla no puede decir que no hay alarmas.
  TEST_ASSERT_TRUE(f.state == AlarmLogState::Failed);
  TEST_ASSERT_TRUE(alarm_log_tick(&f, 9000) == AlarmLogAction::None);
}

void test_late_answer_replaces_the_failure(void) {
  AlarmLogFetch f;
  alarm_log_asked(&f, 0);
  alarm_log_tick(&f, 2000);
  alarm_log_tick(&f, 4000);
  alarm_log_received(&f);
  TEST_ASSERT_TRUE(f.state == AlarmLogState::Read);
}

void test_asking_again_starts_over(void) {
  AlarmLogFetch f;
  alarm_log_asked(&f, 0);
  alarm_log_tick(&f, 2000);
  alarm_log_tick(&f, 4000);
  alarm_log_asked(&f, 10000);
  TEST_ASSERT_TRUE(f.state == AlarmLogState::Reading);
  TEST_ASSERT_TRUE(alarm_log_tick(&f, 12000) == AlarmLogAction::AskAgain);
}

void test_survives_millis_wrap(void) {
  AlarmLogFetch f;
  const uint32_t t0 = 0xFFFFFC00u; // 1024 ms antes del desborde
  alarm_log_asked(&f, t0);
  TEST_ASSERT_TRUE(alarm_log_tick(&f, t0 + 10) == AlarmLogAction::None);
  TEST_ASSERT_TRUE(alarm_log_tick(&f, t0 + 2000u) == AlarmLogAction::AskAgain);
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_answer_in_time_is_read);
  RUN_TEST(test_no_answer_asks_once_more_then_fails);
  RUN_TEST(test_late_answer_replaces_the_failure);
  RUN_TEST(test_asking_again_starts_over);
  RUN_TEST(test_survives_millis_wrap);
  return UNITY_END();
}
