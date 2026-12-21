// What decides each step of the hardware test (hw_test_judge.h).
#include <cmath>
#include <cstring>
#include <unity.h>

#include "hw_test_judge.h"

namespace {

FanTestReport fanOk()
{
  FanTestReport r    = {};
  r.done             = true;
  r.feedback_decided = true;
  r.has_feedback     = true;
  r.amps             = 0.07f;
  r.rpm              = 3500.0;
  return r;
}

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_standby(void)
{
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeStandby(true, 0.40f).status);
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeStandby(true, 1.0f).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeStandby(true, 1.01f).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeStandby(false, 0.0f).status);
}

void test_fan(void)
{
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeFan(fanOk()).status);
  FanTestReport r = fanOk();
  r.current_low   = true;
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeFan(r).status);
  r                = fanOk();
  r.outlet_blocked = true;
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeFan(r).status);
  r      = fanOk();
  r.done = false;
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeFan(r).status);
}

void test_fan_rpm(void)
{
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeFanRpm(fanOk()).status);
  TEST_ASSERT_EQUAL_STRING("3500 rpm", hwJudgeFanRpm(fanOk()).detail);
  FanTestReport r = fanOk();
  r.has_feedback  = false;
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeFanRpm(r).status);
  r         = fanOk();
  r.rpm_low = true;
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeFanRpm(r).status);
}

void test_heater_limits_scale_with_the_duty(void)
{
  // 12 A at full duty, the most seen on the bench, is 4.8 A at 102/255.
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeHeater(true, 4.8f, false).status);
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeHeater(true, 0.6f, false).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeHeater(true, 0.59f, false).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeHeater(true, 6.6f, false).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeHeater(false, 0.0f, false).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeHeater(true, 4.8f, true).status);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 1.5f * kHwHeaterDuty / 255.0f, kHwHeaterMinA);
}

void test_lamp_reversed(void)
{
  // Bench V19, 2026-12-16, 10 % for 5 s: 0.10 to 0.13 A the right way round,
  // 0.000 A reversed.
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeLamp(true, 0.10f, false).status);
  const HwJudgement rev = hwJudgeLamp(true, 0.0f, false);
  TEST_ASSERT_EQUAL(FTEST_FAIL, rev.status);
  TEST_ASSERT_NOT_NULL(strstr(rev.detail, "reversed"));
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeLamp(true, 0.049f, false).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeLamp(true, 0.10f, true).status);
}

void test_humidifier(void)
{
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeHumidifier(true, 0.30f, false, false).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeHumidifier(true, 0.01f, false, false).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeHumidifier(true, 0.90f, false, false).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeHumidifier(true, 0.30f, true, false).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeHumidifier(false, 0.0f, false, false).status);
}

void test_heap_and_skin(void)
{
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeHeap(41u * 1024u, "DC").status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeHeap(39u * 1024u, "DC").status);
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeSkin(true, true, 25.0f).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeSkin(true, true, 0.5f).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeSkin(false, true, 25.0f).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeSkin(true, false, 25.0f).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeSkin(true, true, NAN).status);
}

HwModemView modemView()
{
  HwModemView v = {};
  v.enabled     = true;
  v.csq         = -1;
  v.reg         = -1;
  return v;
}

void test_gsm_at(void)
{
  HwModemView v = modemView();
  TEST_ASSERT_EQUAL(FTEST_RUNNING, hwJudgeGsmAt(v, 44000).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeGsmAt(v, 45000).status);
  v.answered = true;
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeGsmAt(v, 0).status);
  v.enabled = false;
  TEST_ASSERT_EQUAL(FTEST_SKIP, hwJudgeGsmAt(v, 0).status);
}

void test_gsm_sim(void)
{
  HwModemView v = modemView();
  v.answered    = true;
  TEST_ASSERT_EQUAL(FTEST_RUNNING, hwJudgeGsmSim(v, 14000).status);
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeGsmSim(v, 15000).status);
  TEST_ASSERT_EQUAL_STRING("no sim", hwJudgeGsmSim(v, 15000).detail);
  v.pin = true;
  TEST_ASSERT_EQUAL(FTEST_FAIL, hwJudgeGsmSim(v, 1000).status);
  TEST_ASSERT_EQUAL_STRING("pin needed", hwJudgeGsmSim(v, 1000).detail);
  v.pin       = false;
  v.sim_ready = true;
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeGsmSim(v, 0).status);
}

void test_gsm_signal(void)
{
  HwModemView v = modemView();
  TEST_ASSERT_EQUAL(FTEST_SKIP, hwJudgeGsmSignal(v, 0, false).status);
  v.wifi_up = true;
  v.csq     = 20;
  TEST_ASSERT_EQUAL(FTEST_SKIP, hwJudgeGsmSignal(v, 0, true).status);
  v.wifi_up = false;
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeGsmSignal(v, 0, true).status);
  TEST_ASSERT_EQUAL_STRING("csq 20", hwJudgeGsmSignal(v, 0, true).detail);
  v.csq = 99;
  TEST_ASSERT_EQUAL(FTEST_RUNNING, hwJudgeGsmSignal(v, 14000, true).status);
  TEST_ASSERT_EQUAL(FTEST_WARN, hwJudgeGsmSignal(v, 15000, true).status);
  v.csq = 0;
  TEST_ASSERT_EQUAL(FTEST_WARN, hwJudgeGsmSignal(v, 15000, true).status);
}

void test_gsm_net(void)
{
  HwModemView v = modemView();
  TEST_ASSERT_EQUAL(FTEST_SKIP, hwJudgeGsmNet(v, 0, false).status);
  v.reg = 3;
  TEST_ASSERT_EQUAL(FTEST_RUNNING, hwJudgeGsmNet(v, 29000, true).status);
  TEST_ASSERT_EQUAL(FTEST_WARN, hwJudgeGsmNet(v, 30000, true).status);
  TEST_ASSERT_EQUAL_STRING("sim refused", hwJudgeGsmNet(v, 30000, true).detail);
  v.reg = 1;
  TEST_ASSERT_EQUAL_STRING("no data", hwJudgeGsmNet(v, 30000, true).detail);
  v.reg = 2;
  TEST_ASSERT_EQUAL_STRING("no network", hwJudgeGsmNet(v, 30000, true).detail);
  v.ppp = true;
  TEST_ASSERT_EQUAL(FTEST_PASS, hwJudgeGsmNet(v, 0, true).status);
}

void test_detail_fits_the_line(void)
{
  char line[FTEST_TX_LINE_MAX];
  const HwJudgement j = hwJudgeHeap(4000000000u, "IncuNest-DC 1.2.3-very-long-tag");
  TEST_ASSERT_TRUE(strlen(j.detail) <= FTEST_DETAIL_MAX);
  TEST_ASSERT_TRUE(ftest_format_result(line, sizeof(line), FTEST_MB_SYSINFO, j.status, j.detail) > 0);
}

void test_combine_takes_the_worst(void)
{
  const HwJudgement pass = hwMake(FTEST_PASS, "fan");
  const HwJudgement warn = hwMake(FTEST_WARN, "w");
  const HwJudgement fail = hwMake(FTEST_FAIL, "lamp reversed");
  TEST_ASSERT_EQUAL_STRING("fan, fan, fan", hwCombine(pass, pass, pass).detail);
  TEST_ASSERT_EQUAL_STRING("lamp reversed", hwCombine(pass, warn, fail).detail);
  TEST_ASSERT_EQUAL(FTEST_WARN, hwCombine(pass, warn, pass).status);
}

void test_average_counts_each_sample_once(void)
{
  HwAverage avg;
  avg.start(7);
  avg.add(7, 100.0f); // the sample already there when it started
  TEST_ASSERT_FALSE(avg.any());
  avg.add(8, 1.0f);
  avg.add(8, 1.0f);
  avg.add(9, 3.0f);
  TEST_ASSERT_EQUAL_UINT32(2, avg.count());
  TEST_ASSERT_FLOAT_WITHIN(1e-6f, 2.0f, avg.mean());
}

void test_tally(void)
{
  HwTally t;
  t.add(FTEST_PASS);
  t.add(FTEST_FAIL);
  t.add(FTEST_SKIP);
  t.add(FTEST_WARN);
  t.add(FTEST_RUNNING);
  TEST_ASSERT_EQUAL_UINT(1, t.pass);
  TEST_ASSERT_EQUAL_UINT(1, t.fail);
  TEST_ASSERT_EQUAL_UINT(1, t.skip);
  TEST_ASSERT_EQUAL_UINT(1, t.warn);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_standby);
  RUN_TEST(test_fan);
  RUN_TEST(test_fan_rpm);
  RUN_TEST(test_heater_limits_scale_with_the_duty);
  RUN_TEST(test_lamp_reversed);
  RUN_TEST(test_humidifier);
  RUN_TEST(test_heap_and_skin);
  RUN_TEST(test_detail_fits_the_line);
  RUN_TEST(test_combine_takes_the_worst);
  RUN_TEST(test_average_counts_each_sample_once);
  RUN_TEST(test_tally);
  RUN_TEST(test_gsm_at);
  RUN_TEST(test_gsm_sim);
  RUN_TEST(test_gsm_signal);
  RUN_TEST(test_gsm_net);
  return UNITY_END();
}
