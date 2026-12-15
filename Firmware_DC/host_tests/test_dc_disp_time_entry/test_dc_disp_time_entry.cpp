// Setting the time by hand from the display (stage D6, disp_time_entry of
// incunest_dc_display_logic). The order built is read back with
// hmiParseSetTime() of incunest_dc_hmi_link, the reader of the board.
#include <unity.h>

#include <cstring>

#include "civil_time.h"
#include "disp_time_entry.h"
#include "hmi_link.h"

using Status = DispTimeRequest::Status;

void setUp(void) {}
void tearDown(void) {}

void test_a_complete_valid_entry(void)
{
  DispTimeFields f = {};
  unsigned last = 0;
  TEST_ASSERT_EQUAL(DispTimeCheck::Ok, dispTimeEntryCheck("1512261740", &f, &last));
  TEST_ASSERT_EQUAL_INT(2026, f.year);
  TEST_ASSERT_EQUAL_UINT(12, f.month);
  TEST_ASSERT_EQUAL_UINT(15, f.day);
  TEST_ASSERT_EQUAL_UINT(17, f.hour);
  TEST_ASSERT_EQUAL_UINT(40, f.minute);
  TEST_ASSERT_EQUAL_UINT(31, last);
  TEST_ASSERT_EQUAL(DispTimeCheck::Ok, dispTimeEntryCheck("1512261740", nullptr, nullptr));
}

void test_incomplete_or_not_digits(void)
{
  TEST_ASSERT_EQUAL(DispTimeCheck::Incomplete, dispTimeEntryCheck(nullptr, nullptr, nullptr));
  TEST_ASSERT_EQUAL(DispTimeCheck::Incomplete, dispTimeEntryCheck("", nullptr, nullptr));
  TEST_ASSERT_EQUAL(DispTimeCheck::Incomplete, dispTimeEntryCheck("151226174", nullptr, nullptr));
  TEST_ASSERT_EQUAL(DispTimeCheck::Incomplete, dispTimeEntryCheck("15122617400", nullptr, nullptr));
  TEST_ASSERT_EQUAL(DispTimeCheck::Incomplete, dispTimeEntryCheck("15122617a0", nullptr, nullptr));
}

void test_each_field_out_of_range_in_the_order_of_the_current_display(void)
{
  unsigned last = 99;
  TEST_ASSERT_EQUAL(DispTimeCheck::Month, dispTimeEntryCheck("1500261740", nullptr, &last));
  TEST_ASSERT_EQUAL_UINT(0, last);
  TEST_ASSERT_EQUAL(DispTimeCheck::Month, dispTimeEntryCheck("1513261740", nullptr, nullptr));
  TEST_ASSERT_EQUAL(DispTimeCheck::Year, dispTimeEntryCheck("1512201740", nullptr, nullptr));
  TEST_ASSERT_EQUAL(DispTimeCheck::Ok, dispTimeEntryCheck("1512211740", nullptr, nullptr));
  TEST_ASSERT_EQUAL(DispTimeCheck::Ok, dispTimeEntryCheck("1512991740", nullptr, nullptr));
  TEST_ASSERT_EQUAL(DispTimeCheck::Day, dispTimeEntryCheck("0012261740", nullptr, nullptr));
  TEST_ASSERT_EQUAL(DispTimeCheck::Day, dispTimeEntryCheck("3111261740", nullptr, &last));
  TEST_ASSERT_EQUAL_UINT(30, last);
  TEST_ASSERT_EQUAL(DispTimeCheck::Hour, dispTimeEntryCheck("1512262400", nullptr, nullptr));
  TEST_ASSERT_EQUAL(DispTimeCheck::Minute, dispTimeEntryCheck("1512261760", nullptr, nullptr));
  // The month before the day: 32/13 complains about the month.
  TEST_ASSERT_EQUAL(DispTimeCheck::Month, dispTimeEntryCheck("3213262560", nullptr, nullptr));
}

void test_february(void)
{
  unsigned last = 0;
  TEST_ASSERT_EQUAL(DispTimeCheck::Day, dispTimeEntryCheck("2902261200", nullptr, &last));
  TEST_ASSERT_EQUAL_UINT(28, last);
  TEST_ASSERT_EQUAL(DispTimeCheck::Ok, dispTimeEntryCheck("2902281200", nullptr, &last));
  TEST_ASSERT_EQUAL_UINT(29, last);
  TEST_ASSERT_EQUAL(DispTimeCheck::Day, dispTimeEntryCheck("3002281200", nullptr, nullptr));
}

void test_mask(void)
{
  char m[20];
  dispTimeEntryMask("", m, sizeof(m));
  TEST_ASSERT_EQUAL_STRING("__/__/__ __:__", m);
  dispTimeEntryMask(nullptr, m, sizeof(m));
  TEST_ASSERT_EQUAL_STRING("__/__/__ __:__", m);
  dispTimeEntryMask("151", m, sizeof(m));
  TEST_ASSERT_EQUAL_STRING("15/1_/__ __:__", m);
  dispTimeEntryMask("1512261740", m, sizeof(m));
  TEST_ASSERT_EQUAL_STRING("15/12/26 17:40", m);
  dispTimeEntryMask("15122617409999", m, sizeof(m));
  TEST_ASSERT_EQUAL_STRING("15/12/26 17:40", m);
  char tiny[6];
  dispTimeEntryMask("1512261740", tiny, sizeof(tiny));
  TEST_ASSERT_EQUAL_STRING("15/12", tiny);
}

void test_the_order_is_what_the_board_reads(void)
{
  DispTimeFields f = {};
  TEST_ASSERT_EQUAL(DispTimeCheck::Ok, dispTimeEntryCheck("0501270907", &f, nullptr));
  char line[48];
  const int n = dispBuildSetTime(f, line, sizeof(line));
  TEST_ASSERT_EQUAL_STRING("HMI,SET_TIME,2027,01,05,09,07\n", line);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(strlen(line)), n);
  line[n - 1] = '\0';
  TEST_ASSERT_EQUAL(HmiLine::SetTime, hmiClassify(line));
  uint32_t epoch = 0;
  TEST_ASSERT_TRUE(hmiParseSetTime(line, &epoch));
  uint32_t want = 0;
  TEST_ASSERT_TRUE(civil_to_unix_utc(2027, 1, 5, 9, 7, 0, 0, &want));
  TEST_ASSERT_EQUAL_UINT32(want, epoch);

  char tiny[12];
  TEST_ASSERT_EQUAL_INT(0, dispBuildSetTime(f, tiny, sizeof(tiny)));
  TEST_ASSERT_EQUAL_INT(0, dispBuildSetTime(f, nullptr, 0));
}

void test_time_ack(void)
{
  int r = -1;
  TEST_ASSERT_TRUE(dispParseTimeAck("CTRL,TIME_ACK,0", &r));
  TEST_ASSERT_EQUAL_INT(0, r);
  TEST_ASSERT_TRUE(dispParseTimeAck("CTRL,TIME_ACK,1", &r));
  TEST_ASSERT_EQUAL_INT(1, r);
  TEST_ASSERT_FALSE(dispParseTimeAck("CTRL,TIME_ACK,", &r));
  TEST_ASSERT_FALSE(dispParseTimeAck("CTRL,TIME_ACK", &r));
  TEST_ASSERT_FALSE(dispParseTimeAck("CTRL,TIME_ACK,0,1", &r));
  TEST_ASSERT_FALSE(dispParseTimeAck("CTRL,TIME_ACK,-1", &r));
  TEST_ASSERT_FALSE(dispParseTimeAck("CTRL,TIME_ACK,999", &r));
  TEST_ASSERT_FALSE(dispParseTimeAck("CTRL,TIME,0", &r));
  TEST_ASSERT_FALSE(dispParseTimeAck(nullptr, &r));
}

void test_request_accepted_and_rejected(void)
{
  DispTimeRequest q;
  TEST_ASSERT_EQUAL(Status::Idle, q.status());
  TEST_ASSERT_TRUE(q.start(1000));
  TEST_ASSERT_EQUAL(Status::Waiting, q.status());
  // A second APPLY while waiting is refused and does not restart the wait.
  TEST_ASSERT_FALSE(q.start(2000));
  q.poll(3999);
  TEST_ASSERT_EQUAL(Status::Waiting, q.status());
  q.onAck(0);
  TEST_ASSERT_EQUAL(Status::Accepted, q.status());
  q.poll(60000);
  TEST_ASSERT_EQUAL(Status::Accepted, q.status());
  q.acknowledge();
  TEST_ASSERT_EQUAL(Status::Idle, q.status());

  TEST_ASSERT_TRUE(q.start(70000));
  q.onAck(1);
  TEST_ASSERT_EQUAL(Status::Rejected, q.status());
}

void test_request_times_out_and_drops_the_late_answer(void)
{
  DispTimeRequest q;
  TEST_ASSERT_TRUE(q.start(0xFFFFFF00u)); // across the wrap of the counter
  q.poll(0xFFFFFF00u + DispTimeRequest::kTimeoutMs - 1);
  TEST_ASSERT_EQUAL(Status::Waiting, q.status());
  q.poll(0xFFFFFF00u + DispTimeRequest::kTimeoutMs);
  TEST_ASSERT_EQUAL(Status::NoAnswer, q.status());
  // The answer arrives late: it is nobody's.
  q.onAck(0);
  TEST_ASSERT_EQUAL(Status::NoAnswer, q.status());
  q.acknowledge();
  q.onAck(0);
  TEST_ASSERT_EQUAL(Status::Idle, q.status());
  // acknowledge() while waiting does not cancel the wait.
  TEST_ASSERT_TRUE(q.start(100));
  q.acknowledge();
  TEST_ASSERT_EQUAL(Status::Waiting, q.status());
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_a_complete_valid_entry);
  RUN_TEST(test_incomplete_or_not_digits);
  RUN_TEST(test_each_field_out_of_range_in_the_order_of_the_current_display);
  RUN_TEST(test_february);
  RUN_TEST(test_mask);
  RUN_TEST(test_the_order_is_what_the_board_reads);
  RUN_TEST(test_time_ack);
  RUN_TEST(test_request_accepted_and_rejected);
  RUN_TEST(test_request_times_out_and_drops_the_late_answer);
  return UNITY_END();
}
