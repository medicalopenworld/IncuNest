// When the charger counts as silent (charger_silence.h, PRB-148).
#include <unity.h>

#include "charger_silence.h"

void setUp(void) {}
void tearDown(void) {}

void test_thirty_seconds_of_reads(void)
{
  TEST_ASSERT_EQUAL_UINT16(150, kChargerSilentReads);
}

void test_a_charger_that_answers_is_never_silent(void)
{
  ChargerSilence s;
  TEST_ASSERT_FALSE(s.silent());
  for (int i = 0; i < 1000; ++i) {
    TEST_ASSERT_FALSE(s.update(true));
  }
}

void test_silent_at_the_last_read_of_the_thirty_seconds(void)
{
  ChargerSilence s;
  for (int i = 0; i < kChargerSilentReads - 1; ++i) {
    TEST_ASSERT_FALSE(s.update(false));
  }
  TEST_ASSERT_TRUE(s.update(false));
  TEST_ASSERT_TRUE(s.silent());
}

void test_one_answer_clears_it_and_the_count_starts_again(void)
{
  ChargerSilence s;
  for (int i = 0; i < kChargerSilentReads; ++i) {
    s.update(false);
  }
  TEST_ASSERT_TRUE(s.silent());
  TEST_ASSERT_FALSE(s.update(true));
  for (int i = 0; i < kChargerSilentReads - 1; ++i) {
    TEST_ASSERT_FALSE(s.update(false));
  }
  TEST_ASSERT_TRUE(s.update(false));
}

void test_misses_that_are_not_in_a_row_do_not_add_up(void)
{
  ChargerSilence s;
  for (int round = 0; round < 50; ++round) {
    for (int i = 0; i < kChargerSilentReads - 1; ++i) {
      TEST_ASSERT_FALSE(s.update(false));
    }
    TEST_ASSERT_FALSE(s.update(true));
  }
}

// Weeks of silence: the count does not wrap and the charger does not look
// alive again on its own.
void test_it_stays_silent_however_long(void)
{
  ChargerSilence s;
  for (long i = 0; i < 200000L; ++i) {
    const bool silent = s.update(false);
    if (i >= kChargerSilentReads - 1) {
      TEST_ASSERT_TRUE(silent);
    }
  }
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_thirty_seconds_of_reads);
  RUN_TEST(test_a_charger_that_answers_is_never_silent);
  RUN_TEST(test_silent_at_the_last_read_of_the_thirty_seconds);
  RUN_TEST(test_one_answer_clears_it_and_the_count_starts_again);
  RUN_TEST(test_misses_that_are_not_in_a_row_do_not_add_up);
  RUN_TEST(test_it_stays_silent_however_long);
  return UNITY_END();
}
