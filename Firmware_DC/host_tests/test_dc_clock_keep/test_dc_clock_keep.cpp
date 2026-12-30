// The wall clock kept across a restart of the motherBoard (finding PRB-80).
#include <cstring>
#include <unity.h>

#include "clock_keep.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

constexpr int64_t  kWall = 1797000000LL * 1000000LL; // 2026-12-13, in microseconds
constexpr uint64_t kRtc  = 123456789ull;

ClockKeepRecord ntpRecord()
{
  return clockKeepMake(kWall, kRtc, PROTO_TIME_SOURCE_NTP, 4, TZ_SOURCE_IP);
}

} // namespace

void test_a_restart_gives_the_time_back_plus_what_the_counter_counted(void)
{
  const ClockKeepRestore r = clockKeepRestore(ntpRecord(), kRtc + 3500000ull, true);
  TEST_ASSERT_EQUAL(static_cast<int>(ClockKeepResult::Restored), static_cast<int>(r.result));
  TEST_ASSERT_TRUE(r.wall_us == kWall + 3500000LL);
  TEST_ASSERT_TRUE(r.age_us == 3500000ull);
}

void test_the_time_comes_back_with_its_rank_and_time_zone(void)
{
  const ClockKeepRestore r = clockKeepRestore(ntpRecord(), kRtc + 1000ull, true);
  TEST_ASSERT_EQUAL(PROTO_TIME_SOURCE_NTP, r.source);
  TEST_ASSERT_EQUAL(4, r.tz_quarters);
  TEST_ASSERT_EQUAL(TZ_SOURCE_IP, r.tz_source);

  const ClockKeepRecord nitz =
      clockKeepMake(kWall, kRtc, PROTO_TIME_SOURCE_NITZ, -12, TZ_SOURCE_NITZ);
  const ClockKeepRestore n = clockKeepRestore(nitz, kRtc + 1000ull, true);
  TEST_ASSERT_EQUAL(PROTO_TIME_SOURCE_NITZ, n.source);
  TEST_ASSERT_EQUAL(-12, n.tz_quarters);
  TEST_ASSERT_EQUAL(TZ_SOURCE_NITZ, n.tz_source);
}

// By the protocol a manual time rules only until the next restart: it comes
// back with the rank of the RTC of the display, and its time zone (0, MANUAL)
// stays, because the epoch is still the local time typed.
void test_a_manual_time_comes_back_with_the_rank_of_the_display_rtc(void)
{
  const ClockKeepRecord manual =
      clockKeepMake(kWall, kRtc, PROTO_TIME_SOURCE_MANUAL, 0, TZ_SOURCE_MANUAL);
  const ClockKeepRestore r = clockKeepRestore(manual, kRtc + 1000ull, true);
  TEST_ASSERT_EQUAL(static_cast<int>(ClockKeepResult::Restored), static_cast<int>(r.result));
  TEST_ASSERT_EQUAL(PROTO_TIME_SOURCE_RTC, r.source);
  TEST_ASSERT_EQUAL(0, r.tz_quarters);
  TEST_ASSERT_EQUAL(TZ_SOURCE_MANUAL, r.tz_source);
}

void test_after_a_loss_of_power_nothing_comes_back(void)
{
  const ClockKeepRestore r = clockKeepRestore(ntpRecord(), kRtc + 1000ull, false);
  TEST_ASSERT_EQUAL(static_cast<int>(ClockKeepResult::PowerLost), static_cast<int>(r.result));
  TEST_ASSERT_EQUAL(PROTO_TIME_SOURCE_NONE, r.source);
}

// After power-on the RTC memory holds whatever it holds: noise, or zeros.
void test_noise_in_the_memory_is_not_a_record(void)
{
  ClockKeepRecord zeros;
  std::memset(&zeros, 0, sizeof(zeros));
  TEST_ASSERT_FALSE(clockKeepValid(zeros));
  TEST_ASSERT_EQUAL(static_cast<int>(ClockKeepResult::NoRecord),
                    static_cast<int>(clockKeepRestore(zeros, kRtc, true).result));

  ClockKeepRecord ones;
  std::memset(&ones, 0xA5, sizeof(ones));
  TEST_ASSERT_FALSE(clockKeepValid(ones));
}

void test_one_flipped_bit_spoils_the_record(void)
{
  ClockKeepRecord r = ntpRecord();
  TEST_ASSERT_TRUE(clockKeepValid(r));
  r.wall_us ^= 1LL << 33;
  TEST_ASSERT_FALSE(clockKeepValid(r));
  TEST_ASSERT_EQUAL(static_cast<int>(ClockKeepResult::NoRecord),
                    static_cast<int>(clockKeepRestore(r, kRtc + 1000ull, true).result));
}

void test_a_clock_with_no_time_gives_nothing_back(void)
{
  const ClockKeepRecord none = clockKeepMake(0, kRtc, PROTO_TIME_SOURCE_NONE, 0, TZ_SOURCE_NONE);
  TEST_ASSERT_EQUAL(static_cast<int>(ClockKeepResult::NoTime),
                    static_cast<int>(clockKeepRestore(none, kRtc + 1000ull, true).result));
}

void test_a_counter_behind_the_record_was_cleared(void)
{
  TEST_ASSERT_EQUAL(static_cast<int>(ClockKeepResult::CounterBack),
                    static_cast<int>(clockKeepRestore(ntpRecord(), kRtc - 1ull, true).result));
}

void test_a_record_too_old_is_not_used(void)
{
  TEST_ASSERT_EQUAL(static_cast<int>(ClockKeepResult::Restored),
                    static_cast<int>(clockKeepRestore(ntpRecord(), kRtc + kClockKeepMaxAgeUs, true).result));
  TEST_ASSERT_EQUAL(static_cast<int>(ClockKeepResult::TooOld),
                    static_cast<int>(clockKeepRestore(ntpRecord(), kRtc + kClockKeepMaxAgeUs + 1ull, true).result));
}

void test_the_result_must_be_a_plausible_date(void)
{
  const ClockKeepRecord early =
      clockKeepMake(1000000LL * 1000000LL, kRtc, PROTO_TIME_SOURCE_NTP, 0, TZ_SOURCE_NONE);
  TEST_ASSERT_EQUAL(static_cast<int>(ClockKeepResult::OutOfWindow),
                    static_cast<int>(clockKeepRestore(early, kRtc + 1000ull, true).result));
}

void test_every_result_has_a_name(void)
{
  TEST_ASSERT_EQUAL_STRING("restored", clockKeepResultName(ClockKeepResult::Restored));
  TEST_ASSERT_EQUAL_STRING("power_lost", clockKeepResultName(ClockKeepResult::PowerLost));
  TEST_ASSERT_EQUAL_STRING("out_of_window", clockKeepResultName(ClockKeepResult::OutOfWindow));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_a_restart_gives_the_time_back_plus_what_the_counter_counted);
  RUN_TEST(test_the_time_comes_back_with_its_rank_and_time_zone);
  RUN_TEST(test_a_manual_time_comes_back_with_the_rank_of_the_display_rtc);
  RUN_TEST(test_after_a_loss_of_power_nothing_comes_back);
  RUN_TEST(test_noise_in_the_memory_is_not_a_record);
  RUN_TEST(test_one_flipped_bit_spoils_the_record);
  RUN_TEST(test_a_clock_with_no_time_gives_nothing_back);
  RUN_TEST(test_a_counter_behind_the_record_was_cleared);
  RUN_TEST(test_a_record_too_old_is_not_used);
  RUN_TEST(test_the_result_must_be_a_plausible_date);
  RUN_TEST(test_every_result_has_a_name);
  return UNITY_END();
}
