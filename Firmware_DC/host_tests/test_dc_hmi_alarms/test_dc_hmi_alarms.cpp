// Alarm lines of the link with the display (hmi_alarms.h), step A5 of E1.2.
// Reference: sendAlarmUSB() of Firmware/motherBoard/src/system/security.cpp and
// parse_line() of src/tasks/CommTask.cpp; the display reads CTRL,ALM with
// "CTRL,ALM,%d,%29[^,],%99[^,],%d,%d" (Display_HMI/src/tasks/CommTask.cpp).
#include <unity.h>

#include <cstdio>
#include <cstring>

#include "alarm_policy.h"
#include "alarm_text.h"
#include "hmi_alarms.h"

void setUp(void) {}
void tearDown(void) {}

void test_silence_line(void)
{
  AlarmId id = ALARM_NONE;
  bool on    = false;
  TEST_ASSERT_TRUE(hmiParseAlmSilence("HMI,ALM_SILENCE,3,1", &id, &on));
  TEST_ASSERT_EQUAL(ALARM_AIR_SENSOR_FAULT, id);
  TEST_ASSERT_TRUE(on);
  TEST_ASSERT_TRUE(hmiParseAlmSilence("HMI,ALM_SILENCE,22,0", &id, &on));
  TEST_ASSERT_EQUAL(ALARM_NOISE_HIGH, id);
  TEST_ASSERT_FALSE(on);

  const char *bad[] = {
      "HMI,ALM_SILENCE",       "HMI,ALM_SILENCE,",     "HMI,ALM_SILENCE,3",   "HMI,ALM_SILENCE,3,",
      "HMI,ALM_SILENCE,0,1",   "HMI,ALM_SILENCE,28,1", "HMI,ALM_SILENCE,3,2", "HMI,ALM_SILENCE,3,1,0",
      "HMI,ALM_SILENCE,3,1 ",  "HMI,ALM_SILENCE,-3,1", "HMI,ALM_SILENCE,x,1", "HMI,ALM_SILENCE,3,on",
      "HMI,ALM_SILENCE,0003,1", "HMI,ALM_SILENCE, 3,1", "HMI,ALM_SILENCEX,3,1",
  };
  for (const char *line : bad) {
    id = ALARM_HEATER_FAULT;
    on = true;
    if (hmiParseAlmSilence(line, &id, &on)) {
      TEST_FAIL_MESSAGE(line);
    }
    TEST_ASSERT_EQUAL(ALARM_HEATER_FAULT, id); // untouched
  }
}

void test_reset_line(void)
{
  AlarmId id = ALARM_HEATER_FAULT;
  TEST_ASSERT_TRUE(hmiParseAlmReset("HMI,ALM_RESET,1", &id));
  TEST_ASSERT_EQUAL(1, id);
  TEST_ASSERT_TRUE(hmiParseAlmReset("HMI,ALM_RESET,27", &id));
  TEST_ASSERT_EQUAL(ALARM_COUNT - 1, id);
  TEST_ASSERT_TRUE(hmiParseAlmReset("HMI,ALM_RESET,12", &id));
  TEST_ASSERT_EQUAL(ALARM_HEATER_FAULT, id);
  // Finding PRB-135: no line resets every latched alarm at once.
  const char *all[] = {"HMI,ALM_RESET", "HMI,ALM_RESET,0"};
  for (const char *line : all) {
    id = ALARM_HEATER_FAULT;
    if (hmiParseAlmReset(line, &id)) {
      TEST_FAIL_MESSAGE(line);
    }
    TEST_ASSERT_EQUAL(ALARM_HEATER_FAULT, id); // untouched
  }

  const char *bad[] = {"HMI,ALM_RESET,",  "HMI,ALM_RESET,28", "HMI,ALM_RESET,x", "HMI,ALM_RESET,1,2",
                       "HMI,ALM_RESETS", "HMI,ALM_RESET 1",  "HMI,ALM_RESET,-1"};
  for (const char *line : bad) {
    if (hmiParseAlmReset(line, &id)) {
      TEST_FAIL_MESSAGE(line);
    }
  }
}

void test_description_request_line(void)
{
  AlarmId id = ALARM_NONE;
  TEST_ASSERT_TRUE(hmiParseAlmDescReq("HMI,ALM_DESC_REQ,14", &id));
  TEST_ASSERT_EQUAL(ALARM_HMI_LINK_LOST, id);
  TEST_ASSERT_TRUE(hmiParseAlmDescReq("HMI,ALM_DESC_REQ,0", &id));
  TEST_ASSERT_EQUAL(ALARM_NONE, id);
  TEST_ASSERT_FALSE(hmiParseAlmDescReq("HMI,ALM_DESC_REQ,28", &id));
  TEST_ASSERT_FALSE(hmiParseAlmDescReq("HMI,ALM_DESC_REQ,", &id));
  TEST_ASSERT_FALSE(hmiParseAlmDescReq("HMI,ALM_DESC_REQ,3,1", &id));
  TEST_ASSERT_FALSE(hmiParseAlmDescReq("HMI,ALM_DESC_REQ", &id));
}

void test_lines_without_fields(void)
{
  TEST_ASSERT_TRUE(hmiIsAlmTest("HMI,ALM_TEST"));
  TEST_ASSERT_FALSE(hmiIsAlmTest("HMI,ALM_TEST,1"));
  TEST_ASSERT_FALSE(hmiIsAlmTest("HMI,ALM_TESTX"));
  TEST_ASSERT_TRUE(hmiIsAlmHistoryReq("HMI,ALM_HISTORY_REQ"));
  TEST_ASSERT_FALSE(hmiIsAlmHistoryReq("HMI,ALM_HISTORY_REQ,1"));
}

void test_alarm_line(void)
{
  char line[ALARM_LINE_BUF_SIZE];
  const size_t n = hmiFormatAlarm(line, sizeof(line), ALARM_AIR_THERMAL_CUTOUT, true, ENGLISH);
  TEST_ASSERT_TRUE(n > 0);
  TEST_ASSERT_EQUAL_size_t(strlen(line), n);
  TEST_ASSERT_EQUAL_CHAR('\n', line[n - 1]);

  char expected[ALARM_LINE_BUF_SIZE];
  snprintf(expected, sizeof(expected), "CTRL,ALM,1,!!! %s,%s,1,2\n",
           alarm_title_text(ALARM_AIR_THERMAL_CUTOUT, ENGLISH),
           alarm_action_text(ALARM_AIR_THERMAL_CUTOUT, ENGLISH));
  TEST_ASSERT_EQUAL_STRING(expected, line);

  TEST_ASSERT_TRUE(hmiFormatAlarm(line, sizeof(line), ALARM_NOISE_HIGH, false, SPANISH) > 0);
  snprintf(expected, sizeof(expected), "CTRL,ALM,22,! %s,%s,0,0\n",
           alarm_title_text(ALARM_NOISE_HIGH, SPANISH), alarm_action_text(ALARM_NOISE_HIGH, SPANISH));
  TEST_ASSERT_EQUAL_STRING(expected, line);
}

void test_every_alarm_line_fits_and_is_read_by_the_display(void)
{
  for (int lang = 0; lang < NUM_LANGUAGES; ++lang) {
    for (int a = ALARM_NONE + 1; a < ALARM_COUNT; ++a) {
      for (int active = 0; active <= 1; ++active) {
        char line[ALARM_LINE_BUF_SIZE];
        const size_t n = hmiFormatAlarm(line, sizeof(line), static_cast<AlarmId>(a), active != 0,
                                        static_cast<Language>(lang));
        if (n == 0) {
          char msg[48];
          snprintf(msg, sizeof(msg), "alarm %d, language %d: does not fit", a, lang);
          TEST_FAIL_MESSAGE(msg);
        }
        // The format the display reads it with.
        int id = -1, on = -1, prio = -1;
        char title[ALARM_TITLE_MAX_CHARS + 1] = {0};
        char desc[ALARM_DESC_MAX_CHARS + 1]   = {0};
        const int got = sscanf(line, "CTRL,ALM,%d,%29[^,],%99[^,],%d,%d", &id, title, desc, &on, &prio);
        TEST_ASSERT_EQUAL_INT(5, got);
        TEST_ASSERT_EQUAL_INT(a, id);
        TEST_ASSERT_EQUAL_INT(active, on);
        TEST_ASSERT_EQUAL_INT(alarm_priority(static_cast<AlarmId>(a)), prio);
        TEST_ASSERT_EQUAL_CHAR('!', title[0]); // the priority mark leads the title
      }
    }
  }
}

void test_alarm_line_that_does_not_fit_is_not_written(void)
{
  char line[24];
  TEST_ASSERT_EQUAL_size_t(0, hmiFormatAlarm(line, sizeof(line), ALARM_FAN_FAILURE, true, ENGLISH));
  TEST_ASSERT_EQUAL_size_t(0, hmiFormatAlarmDesc(line, sizeof(line), ALARM_FAN_FAILURE, ENGLISH));
}

void test_description_line(void)
{
  char line[ALARM_LINE_BUF_SIZE + 16];
  for (int a = ALARM_NONE; a < ALARM_COUNT; ++a) {
    const size_t n = hmiFormatAlarmDesc(line, sizeof(line), static_cast<AlarmId>(a), SPANISH);
    TEST_ASSERT_TRUE(n > 0);
    unsigned id = 99;
    char title[ALARM_TITLE_MAX_CHARS + 1] = {0};
    char desc[ALARM_DESC_MAX_CHARS + 1]   = {0};
    TEST_ASSERT_EQUAL_INT(3, sscanf(line, "CTRL,ALM_DESC,%u,%29[^,],%99[^,\n]", &id, title, desc));
    TEST_ASSERT_EQUAL_UINT(a, id);
    TEST_ASSERT_EQUAL_STRING(alarm_title_text(static_cast<AlarmId>(a), SPANISH), title); // no mark here
  }
}

void test_history_line(void)
{
  AlarmHistoryEntry e[2] = {};
  e[0].id           = ALARM_AIR_THERMAL_CUTOUT;
  e[0].priority     = ALARM_PRIORITY_HIGH;
  e[0].resolved     = 1;
  e[0].raisedEpoch  = 1797037407u;
  e[0].clearedEpoch = 1797037409u;
  e[0].limitCenti   = 4000;
  e[0].valueCenti   = 4100;
  e[1].id           = ALARM_SUPPLY_UNDERVOLTAGE;
  e[1].priority     = ALARM_PRIORITY_MEDIUM;

  char line[ALARM_HISTORY_LINE_BUF_SIZE];
  const size_t n = hmiFormatAlarmHistory(line, sizeof(line), e, 2, ENGLISH);
  TEST_ASSERT_TRUE(n > 0);
  char expected[256];
  snprintf(expected, sizeof(expected),
           "CTRL,ALM_HISTORY,2,1,2,1,1797037407,1797037409,4000,4100,%s,13,1,0,0,0,0,0,%s\n",
           alarm_title_text(ALARM_AIR_THERMAL_CUTOUT, ENGLISH),
           alarm_title_text(ALARM_SUPPLY_UNDERVOLTAGE, ENGLISH));
  TEST_ASSERT_EQUAL_STRING(expected, line);

  TEST_ASSERT_TRUE(hmiFormatAlarmHistory(line, sizeof(line), e, 0, ENGLISH) > 0);
  TEST_ASSERT_EQUAL_STRING("CTRL,ALM_HISTORY,0\n", line);
}

void test_full_history_with_the_longest_fields_fits(void)
{
  // Worst case: ten entries, every number at its widest, the longest title.
  AlarmId longest = ALARM_AIR_THERMAL_CUTOUT;
  for (int lang = 0; lang < NUM_LANGUAGES; ++lang) {
    for (int a = ALARM_NONE + 1; a < ALARM_COUNT; ++a) {
      if (strlen(alarm_title_text(static_cast<AlarmId>(a), static_cast<Language>(lang))) >
          strlen(alarm_title_text(longest, static_cast<Language>(lang)))) {
        longest = static_cast<AlarmId>(a);
      }
    }
    AlarmHistoryEntry e[ALARM_HISTORY_CAPACITY];
    for (AlarmHistoryEntry &x : e) {
      x.id           = static_cast<uint8_t>(longest);
      x.priority     = 2;
      x.resolved     = 1;
      x.raisedEpoch  = 4294967295u;
      x.clearedEpoch = 4294967295u;
      x.limitCenti   = -32768;
      x.valueCenti   = -32768;
    }
    char line[ALARM_HISTORY_LINE_BUF_SIZE];
    TEST_ASSERT_TRUE(hmiFormatAlarmHistory(line, sizeof(line), e, ALARM_HISTORY_CAPACITY,
                                           static_cast<Language>(lang)) > 0);
    // And a buffer one entry short takes nothing of it.
    char small[400];
    TEST_ASSERT_EQUAL_size_t(0, hmiFormatAlarmHistory(small, sizeof(small), e, ALARM_HISTORY_CAPACITY,
                                                      static_cast<Language>(lang)));
  }
}

void test_state_fields(void)
{
  TEST_ASSERT_EQUAL_INT(0, hmiAudioSilencedField(0, false)); // no alarms: nothing silenced
  TEST_ASSERT_EQUAL_INT(0, hmiAudioSilencedField(0x2, true));
  TEST_ASSERT_EQUAL_INT(1, hmiAudioSilencedField(0x2, false));
  TEST_ASSERT_EQUAL_INT(0, hmiSilenceLeftField(0));
  TEST_ASSERT_EQUAL_INT(1, hmiSilenceLeftField(1));
  TEST_ASSERT_EQUAL_INT(1, hmiSilenceLeftField(1000));
  TEST_ASSERT_EQUAL_INT(2, hmiSilenceLeftField(1001));
  TEST_ASSERT_EQUAL_INT(600, hmiSilenceLeftField(600000));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_silence_line);
  RUN_TEST(test_reset_line);
  RUN_TEST(test_description_request_line);
  RUN_TEST(test_lines_without_fields);
  RUN_TEST(test_alarm_line);
  RUN_TEST(test_every_alarm_line_fits_and_is_read_by_the_display);
  RUN_TEST(test_alarm_line_that_does_not_fit_is_not_written);
  RUN_TEST(test_description_line);
  RUN_TEST(test_history_line);
  RUN_TEST(test_full_history_with_the_longest_fields_fits);
  RUN_TEST(test_state_fields);
  return UNITY_END();
}
