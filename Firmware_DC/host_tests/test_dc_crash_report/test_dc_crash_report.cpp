// Crash report, pure part (E1.3, step 6).
#include <unity.h>

#include <stdio.h>
#include <string.h>

#include "crash_report.h"

void setUp(void) {}
void tearDown(void) {}

static size_t tail(const char *t, bool cut, char *out, size_t len)
{
  return crashTail(t, strlen(t), cut, out, len);
}

void test_the_last_lines_oldest_first(void)
{
  char out[kCrashTailMax];
  tail("I (1) A: one\nI (2) B: two\nE (3) C: three\n", false, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("I (1) A: one | I (2) B: two | E (3) C: three", out);
}

void test_a_cut_first_line_is_dropped(void)
{
  char out[kCrashTailMax];
  tail("lf of a line\nI (2) B: two\n", true, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("I (2) B: two", out);
}

void test_nothing_breaks_a_json_string(void)
{
  char out[kCrashTailMax];
  tail("\x1b[0;33mW (5) X: say \"hi\" \\ there\x1b[0m\r\n", false, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("W (5) X: say hi  there", out);
}

void test_the_newest_lines_are_kept_when_they_do_not_all_fit(void)
{
  char text[2000] = "";
  for (int i = 0; i < 40; i++) {
    char line[64];
    snprintf(line, sizeof(line), "I (%d) T: line number %02d of the log\n", i, i);
    strcat(text, line);
  }
  char out[120];
  tail(text, false, out, sizeof(out));
  TEST_ASSERT_NOT_NULL(strstr(out, "line number 39"));
  TEST_ASSERT_NULL(strstr(out, "line number 30"));
  TEST_ASSERT_TRUE(strlen(out) < sizeof(out));
}

void test_only_noise_is_said(void)
{
  char out[kCrashTailMax];
  tail("I (1) MEM: idle: internal free=1\nI (2) MEM: idle: internal free=2\n", false, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("(nothing unusual: 2 lines, all periodic traffic)", out);
  TEST_ASSERT_EQUAL_UINT(0, crashTail("", 0, false, out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
}

void test_the_full_log_keeps_its_newest_part(void)
{
  char out[64];
  const char *t = "I (1) A: first line\nI (2) B: second line\nE (3) C: the crash\n";
  crashFullLog(t, strlen(t), false, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("I (1) A: first line | I (2) B: second line | E (3) C: the crash", out);
  char small[40];
  crashFullLog(t, strlen(t), false, small, sizeof(small));
  TEST_ASSERT_EQUAL_STRING("E (3) C: the crash", small);
}

void test_the_telemetry_message(void)
{
  char out[512];
  crashTelemetryJson("PANIC", 2, "E (3) C: x", "comm", "pc=0x4200 0x4201", "", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("{\"Crash_reason\":\"PANIC\",\"Crash_reboots\":2,\"Crash_log\":\"E (3) C: x\","
                           "\"Crash_task\":\"comm\",\"Crash_bt\":\"pc=0x4200 0x4201\"}",
                           out);
  crashTelemetryJson("TASK_WDT", 1, "", "", "", "a | b", out, sizeof(out));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"Crash_log_full\":\"a | b\"}"));
  char small[20];
  TEST_ASSERT_EQUAL_UINT(0, crashTelemetryJson("PANIC", 1, "x", "", "", "", small, sizeof(small)));
}

void test_a_newest_line_longer_than_the_tail_is_cut_not_lost(void)
{
  char text[600] = "I (1) A: before\nE (2) C: ";
  size_t n = strlen(text);
  for (; n < 500; n++) {
    text[n] = 'x';
  }
  text[n++] = '\n';
  text[n]   = '\0';
  char out[64];
  const size_t got = tail(text, false, out, sizeof(out));
  TEST_ASSERT_EQUAL_UINT(sizeof(out) - 1, got);
  TEST_ASSERT_EQUAL_UINT(0, strncmp(out, "E (2) C: xxx", 12));
  TEST_ASSERT_NULL(strstr(out, "nothing unusual"));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_last_lines_oldest_first);
  RUN_TEST(test_a_cut_first_line_is_dropped);
  RUN_TEST(test_nothing_breaks_a_json_string);
  RUN_TEST(test_the_newest_lines_are_kept_when_they_do_not_all_fit);
  RUN_TEST(test_only_noise_is_said);
  RUN_TEST(test_a_newest_line_longer_than_the_tail_is_cut_not_lost);
  RUN_TEST(test_the_full_log_keeps_its_newest_part);
  RUN_TEST(test_the_telemetry_message);
  return UNITY_END();
}
