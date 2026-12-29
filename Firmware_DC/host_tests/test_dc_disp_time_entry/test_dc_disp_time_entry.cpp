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
  // Finding PRB-93: 09:07 typed in UTC+02:00 is 07:07 UTC for the board.
  const int n = dispBuildSetTime(f, 8, line, sizeof(line));
  TEST_ASSERT_EQUAL_STRING("HMI,SET_TIME,2027,01,05,09,07,8\n", line);
  TEST_ASSERT_EQUAL_INT(static_cast<int>(strlen(line)), n);
  line[n - 1] = '\0';
  TEST_ASSERT_EQUAL(HmiLine::SetTime, hmiClassify(line));
  uint32_t epoch = 0;
  int tzq        = 0;
  TEST_ASSERT_TRUE(hmiParseSetTime(line, &epoch, &tzq));
  uint32_t want = 0;
  TEST_ASSERT_TRUE(civil_to_unix_utc(2027, 1, 5, 7, 7, 0, 0, &want));
  TEST_ASSERT_EQUAL_UINT32(want, epoch);
  TEST_ASSERT_EQUAL_INT(8, tzq);

  // Every zone the selector can give is one the board takes.
  for (int q = DispTzChoice::kMinQuarters; q <= DispTzChoice::kMaxQuarters; q++) {
    const int len = dispBuildSetTime(f, q, line, sizeof(line));
    TEST_ASSERT_GREATER_THAN(0, len);
    line[len - 1] = '\0';
    TEST_ASSERT_TRUE_MESSAGE(hmiParseSetTime(line, &epoch, &tzq), line);
    TEST_ASSERT_EQUAL_INT(q, tzq);
  }
  TEST_ASSERT_EQUAL_INT(0, dispBuildSetTime(f, 57, line, sizeof(line)));
  TEST_ASSERT_EQUAL_INT(0, dispBuildSetTime(f, -49, line, sizeof(line)));

  char tiny[12];
  TEST_ASSERT_EQUAL_INT(0, dispBuildSetTime(f, 0, tiny, sizeof(tiny)));
  TEST_ASSERT_EQUAL_INT(0, dispBuildSetTime(f, 0, nullptr, 0));
}

// Finding PRB-93: no zone until the operator touches the selector, and the
// first touch is UTC+00:00 whichever key it is.
void test_no_time_zone_is_proposed(void)
{
  DispTzChoice tz;
  char text[16];
  TEST_ASSERT_FALSE(tz.chosen());
  tz.text(text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("UTC --:--", text);

  tz.stepHour(+1);
  TEST_ASSERT_TRUE(tz.chosen());
  TEST_ASSERT_EQUAL_INT(0, tz.quarters());
  tz.text(text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("UTC+00:00", text);

  tz.reset();
  TEST_ASSERT_FALSE(tz.chosen());
  tz.stepHour(-1);
  TEST_ASSERT_EQUAL_INT(0, tz.quarters());
  tz.reset();
  tz.cycleMinutes();
  TEST_ASSERT_TRUE(tz.chosen());
  TEST_ASSERT_EQUAL_INT(0, tz.quarters());
}

void test_the_time_zone_moves_by_hours_and_by_quarters(void)
{
  DispTzChoice tz;
  char text[16];
  tz.stepHour(+1); // UTC+00:00
  tz.stepHour(+1);
  tz.stepHour(+1);
  tz.text(text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("UTC+02:00", text);
  TEST_ASSERT_EQUAL_INT(8, tz.quarters());

  // Nepal, UTC+05:45.
  tz.stepHour(+1), tz.stepHour(+1), tz.stepHour(+1);
  tz.cycleMinutes(), tz.cycleMinutes(), tz.cycleMinutes();
  tz.text(text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("UTC+05:45", text);
  TEST_ASSERT_EQUAL_INT(23, tz.quarters());
  tz.cycleMinutes(); // back to the whole hour
  TEST_ASSERT_EQUAL_INT(20, tz.quarters());

  // West of UTC the quarters go away from it too: UTC-03:30.
  tz.reset();
  tz.stepHour(-1); // UTC+00:00
  tz.stepHour(-1), tz.stepHour(-1), tz.stepHour(-1);
  tz.cycleMinutes(), tz.cycleMinutes();
  tz.text(text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("UTC-03:30", text);
  TEST_ASSERT_EQUAL_INT(-14, tz.quarters());

  // The ends of the range hold.
  tz.reset();
  for (int i = 0; i < 40; i++) {
    tz.stepHour(+1);
  }
  TEST_ASSERT_EQUAL_INT(56, tz.quarters());
  tz.cycleMinutes(); // UTC+14:15 does not exist
  TEST_ASSERT_EQUAL_INT(56, tz.quarters());
  for (int i = 0; i < 80; i++) {
    tz.stepHour(-1);
  }
  TEST_ASSERT_EQUAL_INT(-48, tz.quarters());
  tz.cycleMinutes();
  TEST_ASSERT_EQUAL_INT(-48, tz.quarters());
  tz.text(text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("UTC-12:00", text);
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
  RUN_TEST(test_no_time_zone_is_proposed);
  RUN_TEST(test_the_time_zone_moves_by_hours_and_by_quarters);
  RUN_TEST(test_time_ack);
  RUN_TEST(test_request_accepted_and_rejected);
  RUN_TEST(test_request_times_out_and_drops_the_late_answer);
  return UNITY_END();
}
