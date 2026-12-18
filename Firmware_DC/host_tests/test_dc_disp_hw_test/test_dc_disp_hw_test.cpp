// The hardware test as the display sees it (disp_hw_test.h).
#include <cstring>
#include <unity.h>

#include "disp_hw_test.h"

namespace {

FtestResult res(unsigned id, FtestStatus st, const char *detail)
{
  FtestResult r = {};
  r.id          = static_cast<uint8_t>(id);
  r.status      = st;
  strncpy(r.detail, detail, FTEST_DETAIL_MAX);
  return r;
}

} // namespace

void setUp(void) {}
void tearDown(void) {}

void test_a_run(void)
{
  DispHwTest t;
  TEST_ASSERT_EQUAL(DispHwTest::Phase::Idle, t.phase());
  t.start(1000);
  TEST_ASSERT_EQUAL(DispHwTest::Phase::Waiting, t.phase());
  t.onResult(res(FTEST_MB_SYSINFO, FTEST_RUNNING, ""), 1100);
  TEST_ASSERT_EQUAL(DispHwTest::Phase::Running, t.phase());
  t.onResult(res(FTEST_MB_SYSINFO, FTEST_PASS, "heap 90KB"), 1200);
  TEST_ASSERT_TRUE(t.row(FTEST_MB_SYSINFO).seen);
  TEST_ASSERT_EQUAL(FTEST_PASS, t.row(FTEST_MB_SYSINFO).status);
  TEST_ASSERT_EQUAL_STRING("heap 90KB", t.row(FTEST_MB_SYSINFO).detail);
  t.onResult(res(FTEST_MB_BUZZER, FTEST_CONFIRM, "heard?"), 1300);
  TEST_ASSERT_EQUAL_UINT(FTEST_MB_BUZZER, t.confirmId());
  t.onResult(res(FTEST_MB_BUZZER, FTEST_PASS, "heard"), 1400);
  TEST_ASSERT_EQUAL_UINT(FTEST_ID_NONE, t.confirmId());
  t.onDone(20, 1, 7, 1);
  TEST_ASSERT_EQUAL(DispHwTest::Phase::Done, t.phase());
  TEST_ASSERT_EQUAL_UINT(1, t.fail());
  // A late line of the run does not change it.
  t.onResult(res(FTEST_MB_SYSINFO, FTEST_FAIL, "x"), 1500);
  TEST_ASSERT_EQUAL(FTEST_PASS, t.row(FTEST_MB_SYSINFO).status);
}

void test_reject_and_no_answer(void)
{
  DispHwTest t;
  t.start(0);
  t.onReject(FTEST_REJECT_CONTROL_ACTIVE);
  TEST_ASSERT_EQUAL(DispHwTest::Phase::Rejected, t.phase());
  TEST_ASSERT_EQUAL(FTEST_REJECT_CONTROL_ACTIVE, t.reject());
  t.start(5000);
  t.poll(5000 + FTEST_MB_RESPONSE_TIMEOUT_MS - 1);
  TEST_ASSERT_EQUAL(DispHwTest::Phase::Waiting, t.phase());
  t.poll(5000 + FTEST_MB_RESPONSE_TIMEOUT_MS);
  TEST_ASSERT_EQUAL(DispHwTest::Phase::NoAnswer, t.phase());
}

void test_stop_and_restart_clear(void)
{
  DispHwTest t;
  t.start(0);
  t.onResult(res(FTEST_MB_STANDBY, FTEST_FAIL, "1.2A"), 10);
  t.stop();
  TEST_ASSERT_EQUAL(DispHwTest::Phase::Stopped, t.phase());
  t.start(20);
  TEST_ASSERT_FALSE(t.row(FTEST_MB_STANDBY).seen);
  const uint32_t s = t.seq();
  t.onResult(res(99, FTEST_PASS, ""), 30); // not a step of the board
  TEST_ASSERT_EQUAL_UINT32(s, t.seq());
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_a_run);
  RUN_TEST(test_reject_and_no_answer);
  RUN_TEST(test_stop_and_restart_clear);
  return UNITY_END();
}
