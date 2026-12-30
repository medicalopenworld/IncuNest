// Service by hours of use on the display (stage D6, disp_service of
// incunest_dc_display_logic): the cases of test_service_state of the current
// display, and the DONE order that waits for the board to confirm it.
#include <unity.h>

#include "disp_service.h"

using Done = DispServiceData::Done;

namespace {

ServiceReport report1(uint8_t id, uint32_t hours, uint32_t threshold)
{
  ServiceReport r = {};
  r.n             = 1;
  r.entry[0]      = ServiceEntry{id, hours, threshold, hours + 1000};
  return r;
}

ServiceReport reportAll(uint32_t heater, uint32_t fan, uint32_t hum, uint32_t photo)
{
  ServiceReport r = {};
  r.n             = 4;
  r.entry[0]      = ServiceEntry{SVC_HEATER, heater, 5000, heater};
  r.entry[1]      = ServiceEntry{SVC_FAN, fan, 10000, fan};
  r.entry[2]      = ServiceEntry{SVC_HUMIDIFIER, hum, 2000, hum};
  r.entry[3]      = ServiceEntry{SVC_PHOTO, photo, 10000, photo};
  return r;
}

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_no_data_before_the_first_report(void)
{
  DispServiceData d;
  TEST_ASSERT_FALSE(d.hasData());
  TEST_ASSERT_FALSE(d.get(SVC_HEATER, nullptr, nullptr));
  TEST_ASSERT_FALSE(d.isDue(SVC_HEATER));
  TEST_ASSERT_EQUAL_UINT32(0, d.dueMask());
}

void test_apply_keeps_hours_and_threshold(void)
{
  DispServiceData d;
  d.apply(reportAll(10, 20, 30, 40));
  uint32_t h = 0, t = 0;
  TEST_ASSERT_TRUE(d.hasData());
  TEST_ASSERT_TRUE(d.get(SVC_HUMIDIFIER, &h, &t));
  TEST_ASSERT_EQUAL_UINT32(30, h);
  TEST_ASSERT_EQUAL_UINT32(2000, t);
  TEST_ASSERT_TRUE(d.get(SVC_PHOTO, &h, nullptr));
  TEST_ASSERT_EQUAL_UINT32(40, h);
}

void test_a_partial_report_keeps_the_other_actuators(void)
{
  DispServiceData d;
  d.apply(reportAll(10, 20, 30, 40));
  d.apply(report1(SVC_FAN, 99, 10000));
  uint32_t h = 0;
  TEST_ASSERT_TRUE(d.get(SVC_FAN, &h, nullptr));
  TEST_ASSERT_EQUAL_UINT32(99, h);
  TEST_ASSERT_TRUE(d.get(SVC_HEATER, &h, nullptr));
  TEST_ASSERT_EQUAL_UINT32(10, h);
}

void test_a_bad_id_is_nothing(void)
{
  DispServiceData d;
  d.apply(report1(SVC_COUNT, 1, 1)); // never from the parser; ignored anyway
  TEST_ASSERT_FALSE(d.hasData());
  TEST_ASSERT_FALSE(d.get(SVC_COUNT, nullptr, nullptr));
  TEST_ASSERT_FALSE(d.isDue(SVC_COUNT));
  TEST_ASSERT_FALSE(d.isDue(200));
}

void test_due_at_the_threshold_and_never_with_threshold_zero(void)
{
  DispServiceData d;
  d.apply(report1(SVC_HUMIDIFIER, 1999, 2000));
  TEST_ASSERT_FALSE(d.isDue(SVC_HUMIDIFIER));
  d.apply(report1(SVC_HUMIDIFIER, 2000, 2000));
  TEST_ASSERT_TRUE(d.isDue(SVC_HUMIDIFIER));
  TEST_ASSERT_EQUAL_UINT32(1u << SVC_HUMIDIFIER, d.dueMask());
  d.apply(report1(SVC_PHOTO, 999999, 0));
  TEST_ASSERT_FALSE(d.isDue(SVC_PHOTO));
  TEST_ASSERT_EQUAL_UINT32(1u << SVC_HUMIDIFIER, d.dueMask());
}

void test_reset_forgets_the_hours(void)
{
  DispServiceData d;
  d.apply(reportAll(6000, 0, 0, 0));
  TEST_ASSERT_TRUE(d.isDue(SVC_HEATER));
  d.reset();
  TEST_ASSERT_FALSE(d.hasData());
  TEST_ASSERT_EQUAL_UINT32(0, d.dueMask());
}

void test_a_report_line_reaches_the_state(void)
{
  ServiceReport r = {};
  TEST_ASSERT_TRUE(
      service_proto_parse_report("CTRL,SERVICE,2,0,5001,5000,7301,3,12,10000,12", &r));
  DispServiceData d;
  d.apply(r);
  TEST_ASSERT_TRUE(d.isDue(SVC_HEATER));
  TEST_ASSERT_FALSE(d.isDue(SVC_PHOTO));
  TEST_ASSERT_FALSE(d.get(SVC_FAN, nullptr, nullptr));
  // Finding PRB-95: the total of the life and the hours of the last service.
  TEST_ASSERT_EQUAL_UINT32(7301, d.lifeHours(SVC_HEATER));
  TEST_ASSERT_EQUAL_UINT32(2300, d.servicedAtHours(SVC_HEATER));
  TEST_ASSERT_EQUAL_UINT32(12, d.lifeHours(SVC_PHOTO));
  TEST_ASSERT_EQUAL_UINT32(0, d.servicedAtHours(SVC_PHOTO));
  TEST_ASSERT_EQUAL_UINT32(0, d.lifeHours(SVC_FAN));
}

// Finding PRB-95: a service noted does not set the total to zero. The hours
// since the service go to zero, and the total stays.
void test_a_service_noted_keeps_the_total(void)
{
  DispServiceData d;
  ServiceReport r = {};
  r.n             = 1;
  r.entry[0]      = ServiceEntry{SVC_HEATER, 5200, 5000, 5200};
  d.apply(r);
  TEST_ASSERT_TRUE(d.isDue(SVC_HEATER));
  TEST_ASSERT_TRUE(d.startDone(SVC_HEATER, 1000));
  r.entry[0] = ServiceEntry{SVC_HEATER, 0, 5000, 5200};
  d.apply(r);
  TEST_ASSERT_EQUAL(DispServiceData::Done::Recorded, d.done());
  TEST_ASSERT_FALSE(d.isDue(SVC_HEATER));
  TEST_ASSERT_EQUAL_UINT32(5200, d.lifeHours(SVC_HEATER));
  TEST_ASSERT_EQUAL_UINT32(5200, d.servicedAtHours(SVC_HEATER));
}

// ---- The reminder ----------------------------------------------------------------

void test_warns_when_due_enabled_and_not_snoozed(void)
{
  DispServiceReminder r;
  TEST_ASSERT_FALSE(r.shouldWarn(true, 0, 100));
  TEST_ASSERT_TRUE(r.shouldWarn(true, 0x4, 100));
  // Disabled does not warn; what is due is still due (the caller's mask).
  TEST_ASSERT_FALSE(r.shouldWarn(false, 0x4, 100));
}

void test_later_is_quiet_for_24_hours(void)
{
  DispServiceReminder r;
  r.snooze(0x4, 1000);
  TEST_ASSERT_FALSE(r.shouldWarn(true, 0x4, 1000));
  TEST_ASSERT_FALSE(r.shouldWarn(true, 0x4, 1000 + kDispServiceSnoozeS - 1));
  TEST_ASSERT_TRUE(r.shouldWarn(true, 0x4, 1000 + kDispServiceSnoozeS));
}

void test_later_across_the_wrap_of_the_clock(void)
{
  DispServiceReminder r;
  const uint32_t t0 = 0xFFFFFFFFu - 100;
  r.snooze(0x1, t0);
  TEST_ASSERT_FALSE(r.shouldWarn(true, 0x1, t0 + 200)); // wrapped, still inside
  TEST_ASSERT_TRUE(r.shouldWarn(true, 0x1, t0 + kDispServiceSnoozeS));
}

void test_a_new_due_actuator_breaks_the_later(void)
{
  DispServiceReminder r;
  r.snooze(0x4, 1000);
  TEST_ASSERT_TRUE(r.shouldWarn(true, 0x4 | 0x8, 1001));
  // The one seen and then serviced does not: only the new one counts.
  TEST_ASSERT_FALSE(r.shouldWarn(true, 0, 1001));
}

void test_later_with_nothing_due_does_no_harm(void)
{
  DispServiceReminder r;
  r.snooze(0, 1000);
  TEST_ASSERT_FALSE(r.shouldWarn(true, 0, 1001));
  TEST_ASSERT_TRUE(r.shouldWarn(true, 0x1, 1001));
}

void test_the_switch_does_not_carry_an_old_later(void)
{
  DispServiceReminder r;
  r.snooze(0x4, 1000);
  r.clear();
  TEST_ASSERT_TRUE(r.shouldWarn(true, 0x4, 1001));
}

// ---- DONE, confirmed by the board ----------------------------------------------------

void test_done_is_recorded_when_the_board_reports_zero_hours(void)
{
  DispServiceData d;
  d.apply(reportAll(6000, 20, 30, 40));
  TEST_ASSERT_EQUAL(Done::Idle, d.done());
  TEST_ASSERT_TRUE(d.startDone(SVC_HEATER, 1000));
  TEST_ASSERT_EQUAL(Done::Waiting, d.done());
  TEST_ASSERT_EQUAL_UINT8(SVC_HEATER, d.doneId());
  d.poll(1000 + DispServiceData::kDoneTimeoutMs - 1);
  TEST_ASSERT_EQUAL(Done::Waiting, d.done());
  d.apply(reportAll(0, 20, 30, 40));
  TEST_ASSERT_EQUAL(Done::Recorded, d.done());
  TEST_ASSERT_FALSE(d.isDue(SVC_HEATER));
  // The outcome stays until the screen has told it.
  d.poll(1000 + 10 * DispServiceData::kDoneTimeoutMs);
  TEST_ASSERT_EQUAL(Done::Recorded, d.done());
  d.acknowledgeDone();
  TEST_ASSERT_EQUAL(Done::Idle, d.done());
}

void test_done_is_not_recorded_without_the_report(void)
{
  DispServiceData d;
  d.apply(reportAll(6000, 20, 30, 40));
  TEST_ASSERT_TRUE(d.startDone(SVC_HEATER, 0xFFFFFF00u)); // across the wrap
  // A report with the hours as they were (the hourly one), or of another
  // actuator at zero, confirms nothing.
  d.apply(reportAll(6000, 0, 30, 40));
  d.apply(report1(SVC_PHOTO, 0, 10000));
  TEST_ASSERT_EQUAL(Done::Waiting, d.done());
  d.poll(0xFFFFFF00u + DispServiceData::kDoneTimeoutMs);
  TEST_ASSERT_EQUAL(Done::NotRecorded, d.done());
  // Too late: the operator was already told it was not recorded. The hours
  // shown are the board's anyway.
  d.apply(reportAll(0, 0, 30, 40));
  TEST_ASSERT_EQUAL(Done::NotRecorded, d.done());
  TEST_ASSERT_FALSE(d.isDue(SVC_HEATER));
  d.acknowledgeDone();
  TEST_ASSERT_EQUAL(Done::Idle, d.done());
}

void test_done_one_at_a_time_and_only_of_a_known_actuator(void)
{
  DispServiceData d;
  TEST_ASSERT_FALSE(d.startDone(SVC_HEATER, 0)); // nothing known yet
  d.apply(report1(SVC_HEATER, 10, 5000));
  TEST_ASSERT_FALSE(d.startDone(SVC_FAN, 0));
  TEST_ASSERT_FALSE(d.startDone(SVC_COUNT, 0));
  TEST_ASSERT_TRUE(d.startDone(SVC_HEATER, 0));
  TEST_ASSERT_FALSE(d.startDone(SVC_HEATER, 1));
  // acknowledgeDone() while waiting does not cancel the wait.
  d.acknowledgeDone();
  TEST_ASSERT_EQUAL(Done::Waiting, d.done());
  // The link is lost meanwhile: the hours are forgotten, the wait ends by
  // its timeout.
  d.reset();
  TEST_ASSERT_EQUAL(Done::Waiting, d.done());
  d.poll(DispServiceData::kDoneTimeoutMs);
  TEST_ASSERT_EQUAL(Done::NotRecorded, d.done());
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_no_data_before_the_first_report);
  RUN_TEST(test_apply_keeps_hours_and_threshold);
  RUN_TEST(test_a_partial_report_keeps_the_other_actuators);
  RUN_TEST(test_a_bad_id_is_nothing);
  RUN_TEST(test_due_at_the_threshold_and_never_with_threshold_zero);
  RUN_TEST(test_reset_forgets_the_hours);
  RUN_TEST(test_a_report_line_reaches_the_state);
  RUN_TEST(test_a_service_noted_keeps_the_total);
  RUN_TEST(test_warns_when_due_enabled_and_not_snoozed);
  RUN_TEST(test_later_is_quiet_for_24_hours);
  RUN_TEST(test_later_across_the_wrap_of_the_clock);
  RUN_TEST(test_a_new_due_actuator_breaks_the_later);
  RUN_TEST(test_later_with_nothing_due_does_no_harm);
  RUN_TEST(test_the_switch_does_not_carry_an_old_later);
  RUN_TEST(test_done_is_recorded_when_the_board_reports_zero_hours);
  RUN_TEST(test_done_is_not_recorded_without_the_report);
  RUN_TEST(test_done_one_at_a_time_and_only_of_a_known_actuator);
  return UNITY_END();
}
