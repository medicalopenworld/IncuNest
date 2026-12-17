// When the display writes its RTC (disp_rtc.h). Ported from
// Firmware/Display_HMI/test/test_rtc_write_policy, same cases.
#include <unity.h>

#include "disp_rtc.h"

void setUp(void) {}
void tearDown(void) {}

static const uint32_t E = 1789482645u;

void test_writes_when_source_improves(void) {
  TEST_ASSERT_TRUE(rtcShouldWrite(E + 1, PROTO_TIME_SOURCE_NTP, E,
                                    PROTO_TIME_SOURCE_RTC));
}

void test_writes_when_manual_beats_ntp(void) {
  TEST_ASSERT_TRUE(rtcShouldWrite(E + 1, PROTO_TIME_SOURCE_MANUAL, E,
                                    PROTO_TIME_SOURCE_NTP));
}

void test_writes_into_empty_chip(void) {
  TEST_ASSERT_TRUE(
      rtcShouldWrite(E, PROTO_TIME_SOURCE_NITZ, 0, PROTO_TIME_SOURCE_NONE));
}

void test_does_not_write_when_source_is_worse(void) {
  TEST_ASSERT_FALSE(rtcShouldWrite(E + 3600, PROTO_TIME_SOURCE_NITZ, E,
                                     PROTO_TIME_SOURCE_NTP));
}

void test_rtc_does_not_overwrite_manual(void) {
  TEST_ASSERT_FALSE(rtcShouldWrite(E + 3600, PROTO_TIME_SOURCE_RTC, E,
                                     PROTO_TIME_SOURCE_MANUAL));
}

void test_does_not_write_without_meaningful_drift(void) {
  TEST_ASSERT_FALSE(
      rtcShouldWrite(E, PROTO_TIME_SOURCE_NTP, E, PROTO_TIME_SOURCE_NTP));
  TEST_ASSERT_FALSE(
      rtcShouldWrite(E + 1, PROTO_TIME_SOURCE_NTP, E, PROTO_TIME_SOURCE_NTP));
  TEST_ASSERT_FALSE(
      rtcShouldWrite(E + 2, PROTO_TIME_SOURCE_NTP, E, PROTO_TIME_SOURCE_NTP));
}

void test_writes_past_the_drift_threshold(void) {
  TEST_ASSERT_TRUE(
      rtcShouldWrite(E + 3, PROTO_TIME_SOURCE_NTP, E, PROTO_TIME_SOURCE_NTP));
}

void test_drift_is_symmetric(void) {
  TEST_ASSERT_TRUE(
      rtcShouldWrite(E, PROTO_TIME_SOURCE_NTP, E + 3, PROTO_TIME_SOURCE_NTP));
  TEST_ASSERT_FALSE(
      rtcShouldWrite(E, PROTO_TIME_SOURCE_NTP, E + 2, PROTO_TIME_SOURCE_NTP));
}

void test_writes_when_chip_has_no_time(void) {
  TEST_ASSERT_TRUE(
      rtcShouldWrite(E, PROTO_TIME_SOURCE_RTC, 0, PROTO_TIME_SOURCE_RTC));
}

void test_never_writes_epoch_zero(void) {
  TEST_ASSERT_FALSE(
      rtcShouldWrite(0, PROTO_TIME_SOURCE_NTP, E, PROTO_TIME_SOURCE_NITZ));
  TEST_ASSERT_FALSE(
      rtcShouldWrite(0, PROTO_TIME_SOURCE_MANUAL, 0, PROTO_TIME_SOURCE_NONE));
}

void test_never_writes_out_of_window_epoch(void) {
  TEST_ASSERT_FALSE(rtcShouldWrite(1609459199u, PROTO_TIME_SOURCE_MANUAL, 0,
                                     PROTO_TIME_SOURCE_NONE));
  TEST_ASSERT_FALSE(rtcShouldWrite(4102444800u, PROTO_TIME_SOURCE_MANUAL, 0,
                                     PROTO_TIME_SOURCE_NONE));
}

void test_unknown_source_never_writes(void) {
  TEST_ASSERT_FALSE(
      rtcShouldWrite(E, PROTO_TIME_SOURCE_NONE, 0, PROTO_TIME_SOURCE_NONE));
  TEST_ASSERT_FALSE(
      rtcShouldWrite(E, PROTO_TIME_SOURCE_NONE, E, PROTO_TIME_SOURCE_RTC));
}

void test_ntp_corrects_a_manual_rtc_after_reboot(void) {
  TEST_ASSERT_TRUE(rtcShouldWrite(E, PROTO_TIME_SOURCE_NTP, E + 7000,
                                    PROTO_TIME_SOURCE_MANUAL));
}

void test_ntp_over_manual_respects_drift_tolerance(void) {
  TEST_ASSERT_FALSE(rtcShouldWrite(E + 2, PROTO_TIME_SOURCE_NTP, E,
                                     PROTO_TIME_SOURCE_MANUAL));
}

void test_nitz_still_does_not_overwrite_manual(void) {
  TEST_ASSERT_FALSE(rtcShouldWrite(E + 3600, PROTO_TIME_SOURCE_NITZ, E,
                                     PROTO_TIME_SOURCE_MANUAL));
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_writes_when_source_improves);
  RUN_TEST(test_writes_when_manual_beats_ntp);
  RUN_TEST(test_writes_into_empty_chip);
  RUN_TEST(test_does_not_write_when_source_is_worse);
  RUN_TEST(test_rtc_does_not_overwrite_manual);
  RUN_TEST(test_does_not_write_without_meaningful_drift);
  RUN_TEST(test_writes_past_the_drift_threshold);
  RUN_TEST(test_drift_is_symmetric);
  RUN_TEST(test_writes_when_chip_has_no_time);
  RUN_TEST(test_never_writes_epoch_zero);
  RUN_TEST(test_never_writes_out_of_window_epoch);
  RUN_TEST(test_unknown_source_never_writes);
  RUN_TEST(test_ntp_corrects_a_manual_rtc_after_reboot);
  RUN_TEST(test_ntp_over_manual_respects_drift_tolerance);
  RUN_TEST(test_nitz_still_does_not_overwrite_manual);
  return UNITY_END();
}
