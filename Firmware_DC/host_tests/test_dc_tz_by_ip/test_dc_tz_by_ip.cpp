// The time zone from the public IP address, pure part (E1.3, step 2).
#include <unity.h>

#include "tz_by_ip.h"

void setUp(void) {}
void tearDown(void) {}

// An answer of the service as it came on 2026-12-13 (the IP left out).
static const char kMadridWinter[] =
    "{\"abbreviation\":\"CET\",\"datetime\":\"2026-12-13T22:43:35.086410+01:00\","
    "\"day_of_week\":0,\"dst\":false,\"dst_from\":null,\"dst_offset\":0,\"dst_until\":null,"
    "\"raw_offset\":3600,\"timezone\":\"Europe/Madrid\",\"unixtime\":1797198215,"
    "\"utc_offset\":\"+01:00\",\"week_number\":50}";

void test_winter_in_madrid_is_four_quarters(void)
{
  int q = 99;
  TEST_ASSERT_TRUE(tzParseWorldTimeOffset(kMadridWinter, &q));
  TEST_ASSERT_EQUAL_INT(4, q);
}

void test_summer_time_adds_the_dst_offset(void)
{
  int q = 0;
  TEST_ASSERT_TRUE(tzParseWorldTimeOffset("{\"raw_offset\":3600,\"dst_offset\":3600}", &q));
  TEST_ASSERT_EQUAL_INT(8, q);
}

void test_negative_and_quarter_hour_zones(void)
{
  int q = 0;
  TEST_ASSERT_TRUE(tzParseWorldTimeOffset("{\"raw_offset\": -18000, \"dst_offset\" : 0}", &q));
  TEST_ASSERT_EQUAL_INT(-20, q); // UTC-5
  TEST_ASSERT_TRUE(tzParseWorldTimeOffset("{\"raw_offset\":20700,\"dst_offset\":0}", &q));
  TEST_ASSERT_EQUAL_INT(23, q); // Nepal, UTC+5:45
  TEST_ASSERT_TRUE(tzParseWorldTimeOffset("{\"raw_offset\":19800,\"dst_offset\":0}", &q));
  TEST_ASSERT_EQUAL_INT(22, q); // India, UTC+5:30
}

void test_what_is_not_taken(void)
{
  int q = 7;
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("{\"raw_offset\":3600}", &q));                      // no dst
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("{\"raw_offset\":null,\"dst_offset\":0}", &q));     // null
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("{\"raw_offset\":\"3600\",\"dst_offset\":0}", &q)); // string
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("{\"raw_offset\":3601,\"dst_offset\":0}", &q));     // not a quarter
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("{\"raw_offset\":54000,\"dst_offset\":0}", &q));    // UTC+15
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("{\"raw_offset\":-46800,\"dst_offset\":0}", &q));   // UTC-13
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("{\"raw_offset\":3600.5,\"dst_offset\":0}", &q));   // not whole
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("<html>rate limited</html>", &q));
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset(nullptr, &q));
  TEST_ASSERT_EQUAL_INT(7, q); // untouched
}

// A body cut short in the middle of a number is not taken: "-3600" of
// "-36000" is a whole number of quarters, UTC-1 instead of UTC-10.
void test_a_body_cut_in_a_number_is_not_taken(void)
{
  int q = 7;
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("{\"dst_offset\":0,\"raw_offset\":-3600", &q));
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("{\"raw_offset\":3600e0,\"dst_offset\":0}", &q));
  // Values that strtol would clamp, or beyond a day, are not added.
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset(
      "{\"raw_offset\":99999999999999999999,\"dst_offset\":-99999999999999999999}", &q));
  TEST_ASSERT_FALSE(tzParseWorldTimeOffset("{\"raw_offset\":90000,\"dst_offset\":-86400}", &q));
  TEST_ASSERT_EQUAL_INT(7, q);
  // The last field of the object ends with its brace.
  TEST_ASSERT_TRUE(tzParseWorldTimeOffset("{\"dst_offset\":0,\"raw_offset\":-36000}", &q));
  TEST_ASSERT_EQUAL_INT(-40, q);
}

void test_extremes_are_taken(void)
{
  int q = 0;
  TEST_ASSERT_TRUE(tzParseWorldTimeOffset("{\"raw_offset\":50400,\"dst_offset\":0}", &q));
  TEST_ASSERT_EQUAL_INT(56, q); // UTC+14
  TEST_ASSERT_TRUE(tzParseWorldTimeOffset("{\"raw_offset\":-43200,\"dst_offset\":0}", &q));
  TEST_ASSERT_EQUAL_INT(-48, q); // UTC-12
}

void test_poll_asks_at_once_then_every_5_min_until_answered(void)
{
  TzPoll p;
  TEST_ASSERT_FALSE(p.due(false, 1000)); // no link, no request
  TEST_ASSERT_TRUE(p.due(true, 1000));
  p.result(false);
  TEST_ASSERT_FALSE(p.due(true, 1000 + TzPoll::kRetryMs - 1));
  TEST_ASSERT_TRUE(p.due(true, 1000 + TzPoll::kRetryMs));
  p.result(true);
  TEST_ASSERT_TRUE(p.resolved());
  TEST_ASSERT_FALSE(p.due(true, 1000 + 2 * TzPoll::kRetryMs));
  TEST_ASSERT_TRUE(p.due(true, 1000 + TzPoll::kRetryMs + TzPoll::kRefreshMs));
  p.result(false); // a failed refresh keeps what was resolved
  TEST_ASSERT_TRUE(p.resolved());
}

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_winter_in_madrid_is_four_quarters);
  RUN_TEST(test_summer_time_adds_the_dst_offset);
  RUN_TEST(test_negative_and_quarter_hour_zones);
  RUN_TEST(test_what_is_not_taken);
  RUN_TEST(test_a_body_cut_in_a_number_is_not_taken);
  RUN_TEST(test_extremes_are_taken);
  RUN_TEST(test_poll_asks_at_once_then_every_5_min_until_answered);
  return UNITY_END();
}
