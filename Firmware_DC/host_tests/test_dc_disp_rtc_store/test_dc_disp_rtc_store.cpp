// The word kept in NVS next to the RTC of the display (disp_rtc.h). Ported
// from Firmware/Display_HMI/test/test_rtc_store, same cases.
#include <unity.h>

#include "disp_rtc.h"

void setUp(void) {}
void tearDown(void) {}

static void roundtrip(int8_t q, uint8_t tzsrc, Proto_TimeSource src) {
  const RtcStoredTz in = {q, tzsrc, src};
  RtcStoredTz out = {99, 99, PROTO_TIME_SOURCE_MANUAL};
  TEST_ASSERT_TRUE(rtcStoreUnpack(rtcStorePack(&in), &out));
  TEST_ASSERT_EQUAL_INT(q, out.tzQuarters);
  TEST_ASSERT_EQUAL_UINT8(tzsrc, out.tzSource);
  TEST_ASSERT_EQUAL_INT(src, out.src);
}

void test_roundtrips_typical(void) {
  roundtrip(8, 1, PROTO_TIME_SOURCE_NTP);
  roundtrip(0, 3, PROTO_TIME_SOURCE_MANUAL);
  roundtrip(4, 2, PROTO_TIME_SOURCE_RTC);
}

void test_roundtrips_range_extremes(void) {
  roundtrip(23, 1, PROTO_TIME_SOURCE_NTP);
  roundtrip(-48, 1, PROTO_TIME_SOURCE_NTP);
  roundtrip(56, 1, PROTO_TIME_SOURCE_NTP);
}

void test_all_zero_tuple_is_not_empty(void) {
  const RtcStoredTz in = {0, 0, PROTO_TIME_SOURCE_NONE};
  const uint32_t word = rtcStorePack(&in);
  TEST_ASSERT_NOT_EQUAL_UINT32(kRtcStoreEmpty, word);
  RtcStoredTz out = {99, 99, PROTO_TIME_SOURCE_MANUAL};
  TEST_ASSERT_TRUE(rtcStoreUnpack(word, &out));
  TEST_ASSERT_EQUAL_INT(0, out.tzQuarters);
  TEST_ASSERT_EQUAL_INT(PROTO_TIME_SOURCE_NONE, out.src);
}

void test_empty_word_is_rejected(void) {
  RtcStoredTz out = {99, 99, PROTO_TIME_SOURCE_MANUAL};
  TEST_ASSERT_FALSE(rtcStoreUnpack(kRtcStoreEmpty, &out));
  TEST_ASSERT_EQUAL_INT(0, out.tzQuarters);
  TEST_ASSERT_EQUAL_UINT8(0, out.tzSource);
  TEST_ASSERT_EQUAL_INT(PROTO_TIME_SOURCE_NONE, out.src);
}

void test_corrupt_word_falls_back_to_unknown(void) {
  RtcStoredTz out = {99, 99, PROTO_TIME_SOURCE_MANUAL};
  TEST_ASSERT_FALSE(rtcStoreUnpack(0xFFFFFFFFu, &out));
  TEST_ASSERT_EQUAL_INT(0, out.tzQuarters);
  TEST_ASSERT_EQUAL_INT(PROTO_TIME_SOURCE_NONE, out.src);
}

void test_rejects_out_of_range_timezone(void) {
  const RtcStoredTz tooLow = {-49, 1, PROTO_TIME_SOURCE_NTP};
  const RtcStoredTz tooHigh = {57, 1, PROTO_TIME_SOURCE_NTP};
  RtcStoredTz out;
  TEST_ASSERT_FALSE(rtcStoreUnpack(rtcStorePack(&tooLow), &out));
  TEST_ASSERT_FALSE(rtcStoreUnpack(rtcStorePack(&tooHigh), &out));
}

void test_rejects_null(void) {
  TEST_ASSERT_EQUAL_UINT32(kRtcStoreEmpty, rtcStorePack(nullptr));
  TEST_ASSERT_FALSE(rtcStoreUnpack(0x12345u, nullptr));
}

void test_fields_do_not_overlap(void) {
  for (int q = -48; q <= 56; q++) {
    roundtrip((int8_t)q, 3, PROTO_TIME_SOURCE_MANUAL);
    roundtrip((int8_t)q, 0, PROTO_TIME_SOURCE_NITZ);
  }
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_roundtrips_typical);
  RUN_TEST(test_roundtrips_range_extremes);
  RUN_TEST(test_all_zero_tuple_is_not_empty);
  RUN_TEST(test_empty_word_is_rejected);
  RUN_TEST(test_corrupt_word_falls_back_to_unknown);
  RUN_TEST(test_rejects_out_of_range_timezone);
  RUN_TEST(test_rejects_null);
  RUN_TEST(test_fields_do_not_overlap);
  return UNITY_END();
}
