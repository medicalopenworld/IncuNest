// What the display reads of the lines of the motherBoard (stage D1 of the
// display, disp_board_state of incunest_dc_display_logic). The writers of the
// board (hmiFormatState(), hmiFormatAlarm() of incunest_dc_hmi_link, and the
// formats of motherBoard/main/tasks/CommTask.cpp) are the contract: these
// tests read what they write.
#include <unity.h>

#include <cstdio>
#include <cstring>
#include <string>

#include "alarm_policy.h"
#include "alarm_text.h"
#include "control_types.h"
#include "hmi_alarms.h"
#include "hmi_link.h"
#include "disp_board_state.h"
// Last: its COMM_STATUS_* macros clash with control_types.h.
#include "protocol.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

HmiStateFields benchFields()
{
  HmiStateFields f     = {};
  f.actuation          = 3;
  f.controlMode        = 1;
  f.airSetpoint        = 33.2;
  f.skinSetpoint       = 36.5;
  f.humiditySetpoint   = 55;
  f.phototherapy       = 1;
  f.audioSilenced      = 0;
  f.serialNumber       = 317;
  f.hwNumber           = 19;
  f.hwRevision         = 'A';
  f.fwVersion          = "DC-0.1.0";
  f.alarmCount         = 2;
  f.skinModeEnabled    = 1;
  f.commStatus         = COMM_STATUS_NONE;
  f.photoTimeRemaining = 118.42;
  f.language           = ENGLISH;
  f.skinProbeState     = SKIN_PROBE_VALID;
  f.alarmBitmask       = (1u << ALARM_FAN_FAILURE) | (1u << ALARM_HEATER_FAULT);
  f.silencedBitmask    = 1u << ALARM_FAN_FAILURE;
  f.alarmTest          = ALARM_TEST_IDLE;
  f.silenceLeftS       = 598;
  f.linkBars           = -1;
  f.latchedBitmask     = 1u << ALARM_HEATER_FAULT;
  f.activeSeq          = 12;
  return f;
}

std::string stateLine(const HmiStateFields &f)
{
  char buf[256];
  TEST_ASSERT_NOT_EQUAL(0, hmiFormatState(buf, sizeof(buf), f));
  std::string s(buf);
  TEST_ASSERT_EQUAL_CHAR('\n', s.back());
  s.pop_back(); // the line reader hands lines on without their end of line
  return s;
}

// The first n fields of a line of the board, as an older board would send it.
std::string firstFields(const std::string &line, int n)
{
  // "CTRL,STATE" holds one comma; field k ends at comma k + 1.
  int commas = 0;
  for (size_t i = 0; i < line.size(); ++i) {
    if (line[i] == ',' && ++commas == n + 2) {
      return line.substr(0, i);
    }
  }
  return line;
}

DispState parsed(const std::string &line)
{
  DispState s = {};
  TEST_ASSERT_TRUE_MESSAGE(dispParseState(line.c_str(), &s), line.c_str());
  return s;
}

void expectRejected(const char *line)
{
  DispState s = {};
  s.fields    = -7;
  TEST_ASSERT_FALSE_MESSAGE(dispParseState(line, &s), line);
  TEST_ASSERT_EQUAL_INT_MESSAGE(-7, s.fields, "a rejected line leaves *out untouched");
}

} // namespace

// ---- CTRL,STATE ----------------------------------------------------------------

void test_state_round_trip_with_the_board_writer(void)
{
  const HmiStateFields f = benchFields();
  const DispState s      = parsed(stateLine(f));
  TEST_ASSERT_EQUAL_INT(24, s.fields);
  TEST_ASSERT_EQUAL_INT(f.actuation, s.actuation);
  TEST_ASSERT_EQUAL_INT(f.controlMode, s.controlMode);
  TEST_ASSERT_EQUAL_DOUBLE(33.2, s.airSetpoint);
  TEST_ASSERT_EQUAL_DOUBLE(36.5, s.skinSetpoint);
  TEST_ASSERT_EQUAL_DOUBLE(55.0, s.humiditySetpoint);
  TEST_ASSERT_EQUAL_INT(1, s.phototherapy);
  TEST_ASSERT_EQUAL_INT(0, s.audioSilenced);
  TEST_ASSERT_EQUAL_INT32(317, s.serialNumber);
  TEST_ASSERT_EQUAL_INT(19, s.hwNumber);
  TEST_ASSERT_EQUAL_CHAR('A', s.hwRevision);
  TEST_ASSERT_EQUAL_STRING("DC-0.1.0", s.fwVersion);
  TEST_ASSERT_EQUAL_INT(2, s.alarmCount);
  TEST_ASSERT_EQUAL_INT(1, s.skinModeEnabled);
  TEST_ASSERT_EQUAL_INT(COMM_STATUS_NONE, s.commStatus);
  TEST_ASSERT_EQUAL_DOUBLE(118.42, s.photoTimeRemaining);
  TEST_ASSERT_EQUAL_INT(ENGLISH, s.language);
  TEST_ASSERT_EQUAL_INT(SKIN_PROBE_VALID, s.skinProbeState);
  TEST_ASSERT_EQUAL_HEX32(f.alarmBitmask, s.alarmBitmask);
  TEST_ASSERT_EQUAL_HEX32(f.silencedBitmask, s.silencedBitmask);
  TEST_ASSERT_EQUAL_INT(ALARM_TEST_IDLE, s.alarmTest);
  TEST_ASSERT_EQUAL_INT(598, s.silenceLeftS);
  TEST_ASSERT_EQUAL_INT(-1, s.linkBars);
  TEST_ASSERT_EQUAL_HEX32(f.latchedBitmask, s.latchedBitmask);
  TEST_ASSERT_EQUAL_UINT32(12, s.activeSeq);
}

void test_state_round_trip_at_the_edges(void)
{
  HmiStateFields f     = benchFields();
  f.actuation          = 0;
  f.controlMode        = 0;
  f.airSetpoint        = 0;
  f.skinSetpoint       = 0;
  f.humiditySetpoint   = 0;
  f.phototherapy       = 0;
  f.audioSilenced      = 1;
  f.serialNumber       = 2147483647L;
  f.fwVersion          = "DC-12345678901234567890"; // 23 characters, the most that fits
  f.alarmCount         = ALARM_COUNT - 1;
  f.commStatus         = COMM_STATUS_WIFI_SERVER;
  f.photoTimeRemaining = 600.0;
  f.language           = PORTUGUESE;
  f.skinProbeState     = 6;
  f.alarmBitmask       = 0x7FFFFEu;
  f.alarmTest          = ALARM_PRIORITY_HIGH;
  f.linkBars           = 4;
  f.activeSeq          = 0xFFFFFFFFu;
  const DispState s    = parsed(stateLine(f));
  TEST_ASSERT_EQUAL_STRING(f.fwVersion, s.fwVersion);
  TEST_ASSERT_EQUAL_INT32(2147483647L, s.serialNumber);
  TEST_ASSERT_EQUAL_HEX32(0x7FFFFEu, s.alarmBitmask);
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_HIGH, s.alarmTest);
  TEST_ASSERT_EQUAL_INT(4, s.linkBars);
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, s.activeSeq);
  TEST_ASSERT_EQUAL_DOUBLE(600.0, s.photoTimeRemaining);

  // One character more of firmware version does not fit DispState: rejected.
  f.fwVersion = "DC-123456789012345678901";
  expectRejected(stateLine(f).c_str());
}

void test_state_of_older_boards_takes_the_safe_defaults(void)
{
  const std::string full = stateLine(benchFields());
  for (int n = 12; n <= 24; ++n) {
    const DispState s = parsed(firstFields(full, n));
    TEST_ASSERT_EQUAL_INT(n, s.fields);
    // The first twelve are always the board's.
    TEST_ASSERT_EQUAL_INT(3, s.actuation);
    TEST_ASSERT_EQUAL_DOUBLE(33.2, s.airSetpoint);
    TEST_ASSERT_EQUAL_STRING("DC-0.1.0", s.fwVersion);
    TEST_ASSERT_EQUAL_INT(2, s.alarmCount);
    // The others: the board's value when present, the default otherwise.
    TEST_ASSERT_EQUAL_INT(n >= 13 ? 1 : 0, s.skinModeEnabled);
    TEST_ASSERT_EQUAL_INT(COMM_STATUS_NONE, s.commStatus);
    TEST_ASSERT_EQUAL_DOUBLE(n >= 15 ? 118.42 : 0.0, s.photoTimeRemaining);
    TEST_ASSERT_EQUAL_INT(n >= 16 ? ENGLISH : SPANISH, s.language);
    TEST_ASSERT_EQUAL_INT(n >= 17 ? SKIN_PROBE_VALID : SKIN_PROBE_NOT_CONNECTED, s.skinProbeState);
    TEST_ASSERT_EQUAL_HEX32(n >= 18 ? benchFields().alarmBitmask : 0xFFFFFFFFu, s.alarmBitmask);
    TEST_ASSERT_EQUAL_HEX32(n >= 19 ? benchFields().silencedBitmask : 0u, s.silencedBitmask);
    TEST_ASSERT_EQUAL_INT(ALARM_TEST_IDLE, s.alarmTest);
    TEST_ASSERT_EQUAL_INT(n >= 21 ? 598 : 0, s.silenceLeftS);
    TEST_ASSERT_EQUAL_INT(-1, s.linkBars);
    TEST_ASSERT_EQUAL_HEX32(n >= 23 ? benchFields().latchedBitmask : 0u, s.latchedBitmask);
    TEST_ASSERT_EQUAL_UINT32(n >= 24 ? 12u : 0u, s.activeSeq);
  }
  // A board that sends commStatus and linkBars gets them.
  HmiStateFields f = benchFields();
  f.commStatus     = COMM_STATUS_GPRS_SERVER;
  f.linkBars       = 2;
  f.alarmTest      = ALARM_PRIORITY_MEDIUM;
  const DispState s = parsed(firstFields(stateLine(f), 22));
  TEST_ASSERT_EQUAL_INT(COMM_STATUS_GPRS_SERVER, s.commStatus);
  TEST_ASSERT_EQUAL_INT(2, s.linkBars);
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_MEDIUM, s.alarmTest);
}

void test_state_malformed_lines_are_rejected(void)
{
  const std::string full = stateLine(benchFields());
  // Too few fields, and text after the last one.
  expectRejected(firstFields(full, 11).c_str());
  expectRejected((full + ",7").c_str());
  expectRejected((full + ",").c_str());
  expectRejected((full + " ").c_str());
  // Not the message.
  expectRejected("CTRL,STATE");
  expectRejected("CTRL,STATEX,0,1,33.00,36.50,55,0,0,317,19,A,DC,0");
  expectRejected(nullptr);

  const char *base = "CTRL,STATE,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s,%s";
  const char *good[24] = {"3", "1", "33.20", "36.50", "55", "1", "0", "317", "19", "A", "DC-0.1.0", "2",
                          "1", "0", "118.42", "1", "2", "0x1020", "0x20", "255", "598", "-1", "0x1000", "12"};
  char line[512];
  auto build = [&](int idx, const char *value) {
    const char *v[24];
    for (int i = 0; i < 24; ++i) {
      v[i] = (i == idx) ? value : good[i];
    }
    snprintf(line, sizeof(line), base, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10],
             v[11], v[12], v[13], v[14], v[15], v[16], v[17], v[18], v[19], v[20], v[21], v[22], v[23]);
    return line;
  };
  // The reference line is accepted.
  {
    DispState s = {};
    TEST_ASSERT_TRUE(dispParseState(build(-1, ""), &s));
  }
  struct Bad {
    int idx;
    const char *value;
  };
  const Bad bad[] = {
      {0, "4"},        {0, "-1"},     {0, "x"},        {0, ""},      {0, " 1"},     {0, "+1"},
      {1, "2"},        {2, "nan"},    {2, "inf"},      {2, "-inf"},  {2, "1e999"},  {2, "0x10"},
      {2, "100.01"},   {2, "-0.5"},   {3, "NAN"},      {4, "abc"},   {5, "2"},      {6, "2"},
      {7, "3x"},       {8, "-1"},     {9, "AB"},       {9, ""},      {11, "24"},    {11, "-1"},
      {12, "2"},       {13, "5"},     {14, "601.0"},   {14, "-1"},   {14, "nan"},   {15, "4"},
      {16, "7"},       {16, "-1"},    {17, "0x"},      {17, "1020"}, {17, "0x123456789"},
      {17, "0xG"},     {18, "20"},    {19, "3"},       {19, "256"},  {19, "254"},   {20, "-1"},
      {21, "-2"},      {21, "5"},     {22, "0x1000z"}, {23, "-1"},   {23, "4294967296"},
      {23, "1.5"},
  };
  for (const Bad &b : bad) {
    expectRejected(build(b.idx, b.value));
  }
}

// ---- CTRL,TEL ------------------------------------------------------------------

void test_tel_and_its_sentinels(void)
{
  // As send_tel_to_hmi() writes it: "CTRL,TEL,%.1f,%.1f,%d,%d".
  char buf[64];
  snprintf(buf, sizeof(buf), "CTRL,TEL,%.1f,%.1f,%d,%d", 33.04, 36.46, 57, COMM_STATUS_NONE);
  DispTel t = {};
  TEST_ASSERT_TRUE(dispParseTel(buf, &t));
  TEST_ASSERT_TRUE(t.air_valid);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 33.0f, t.air_c);
  TEST_ASSERT_TRUE(t.skin_valid);
  TEST_ASSERT_FLOAT_WITHIN(0.001f, 36.5f, t.skin_c);
  TEST_ASSERT_TRUE(t.hum_valid);
  TEST_ASSERT_EQUAL_INT(57, t.hum_pct);

  snprintf(buf, sizeof(buf), "CTRL,TEL,%.1f,%.1f,%d,%d", PROTO_TEL_TEMP_UNAVAILABLE,
           PROTO_TEL_TEMP_UNAVAILABLE, PROTO_TEL_HUM_UNAVAILABLE, COMM_STATUS_NONE);
  TEST_ASSERT_EQUAL_STRING("CTRL,TEL,-999.0,-999.0,-1,0", buf);
  TEST_ASSERT_TRUE(dispParseTel(buf, &t));
  TEST_ASSERT_FALSE(t.air_valid);
  TEST_ASSERT_FALSE(t.skin_valid);
  TEST_ASSERT_FALSE(t.hum_valid);

  // A real cold reading is valid; 0 is a reading, not "no reading".
  TEST_ASSERT_TRUE(dispParseTel("CTRL,TEL,-5.0,0.0,0,0", &t));
  TEST_ASSERT_TRUE(t.air_valid);
  TEST_ASSERT_TRUE(t.skin_valid);
  TEST_ASSERT_TRUE(t.hum_valid);
  TEST_ASSERT_EQUAL_INT(0, t.hum_pct);

  DispTel keep = {};
  keep.hum_pct = 77;
  const char *bad[] = {
      "CTRL,TEL,33.0,36.0,55",          "CTRL,TEL,33.0,36.0,55,0,0", "CTRL,TEL,nan,36.0,55,0",
      "CTRL,TEL,33.0,inf,55,0",         "CTRL,TEL,33.0,36.0,-2,0",   "CTRL,TEL,33.0,36.0,101,0",
      "CTRL,TEL,33.0,36.0,55,5",        "CTRL,TEL,33.0,36.0,55.5,0", "CTRL,TEL,,36.0,55,0",
      "CTRL,TELX,33.0,36.0,55,0",       "CTRL,TEL,33.0,36.0,55,0 ",
  };
  for (const char *l : bad) {
    TEST_ASSERT_FALSE_MESSAGE(dispParseTel(l, &keep), l);
    TEST_ASSERT_EQUAL_INT(77, keep.hum_pct);
  }
}

// ---- CTRL,DUTY -----------------------------------------------------------------

void test_duty(void)
{
  DispDuty d = {};
  TEST_ASSERT_TRUE(dispParseDuty("CTRL,DUTY,0,255", &d));
  TEST_ASSERT_EQUAL_INT(0, d.heater);
  TEST_ASSERT_EQUAL_INT(255, d.humidifier);
  TEST_ASSERT_TRUE(dispParseDuty("CTRL,DUTY,128,7", &d));
  TEST_ASSERT_EQUAL_INT(128, d.heater);
  const char *bad[] = {"CTRL,DUTY,256,0", "CTRL,DUTY,-1,0", "CTRL,DUTY,1", "CTRL,DUTY,1,2,3",
                       "CTRL,DUTY,1,x", "CTRL,DUTY,1.5,2"};
  for (const char *l : bad) {
    TEST_ASSERT_FALSE_MESSAGE(dispParseDuty(l, &d), l);
  }
  TEST_ASSERT_EQUAL_INT(128, d.heater);
}

// ---- CTRL,TIME -----------------------------------------------------------------

void test_time_and_its_epoch_range(void)
{
  DispTime t = {};
  char buf[64];
  // As send_time_to_hmi() writes it.
  snprintf(buf, sizeof(buf), "CTRL,TIME,%lu,%d,%d,%d", 1797071400ul, 4, TZ_SOURCE_IP,
           PROTO_TIME_SOURCE_NTP);
  TEST_ASSERT_TRUE(dispParseTime(buf, &t));
  TEST_ASSERT_EQUAL_UINT32(1797071400u, t.epoch);
  TEST_ASSERT_EQUAL_INT(4, t.tz_quarters);
  TEST_ASSERT_EQUAL_INT(TZ_SOURCE_IP, t.tz_source);
  TEST_ASSERT_EQUAL_INT(PROTO_TIME_SOURCE_NTP, t.time_source);

  // No time yet.
  TEST_ASSERT_TRUE(dispParseTime("CTRL,TIME,0,0,0,0", &t));
  TEST_ASSERT_EQUAL_UINT32(0, t.epoch);
  // Edges of the range [PROTO_EPOCH_MIN, PROTO_EPOCH_MAX).
  snprintf(buf, sizeof(buf), "CTRL,TIME,%u,0,0,0", PROTO_EPOCH_MIN);
  TEST_ASSERT_TRUE(dispParseTime(buf, &t));
  snprintf(buf, sizeof(buf), "CTRL,TIME,%u,0,0,0", PROTO_EPOCH_MAX - 1u);
  TEST_ASSERT_TRUE(dispParseTime(buf, &t));
  TEST_ASSERT_EQUAL_UINT32(PROTO_EPOCH_MAX - 1u, t.epoch);

  // An older board sends the epoch alone: no zone, no source.
  TEST_ASSERT_TRUE(dispParseTime("CTRL,TIME,1797071400", &t));
  TEST_ASSERT_EQUAL_INT(0, t.tz_quarters);
  TEST_ASSERT_EQUAL_INT(TZ_SOURCE_NONE, t.tz_source);
  TEST_ASSERT_EQUAL_INT(PROTO_TIME_SOURCE_NONE, t.time_source);
  // Zone edges.
  TEST_ASSERT_TRUE(dispParseTime("CTRL,TIME,1797071400,-48,1,1", &t));
  TEST_ASSERT_EQUAL_INT(-48, t.tz_quarters);
  TEST_ASSERT_TRUE(dispParseTime("CTRL,TIME,1797071400,56,3,4", &t));

  char before[64];
  snprintf(before, sizeof(before), "CTRL,TIME,%u,0,0,0", PROTO_EPOCH_MIN - 1u);
  char after[64];
  snprintf(after, sizeof(after), "CTRL,TIME,%u,0,0,0", PROTO_EPOCH_MAX);
  const char *bad[] = {before, after, "CTRL,TIME,-1,0,0,0", "CTRL,TIME,1797071400,57,0,0",
                       "CTRL,TIME,1797071400,-49,0,0", "CTRL,TIME,1797071400,0,4,0",
                       "CTRL,TIME,1797071400,0,0,5", "CTRL,TIME,1797071400,0,0,0,0", "CTRL,TIME,",
                       "CTRL,TIME,4294967296,0,0,0"};
  DispTime keep = {};
  keep.epoch    = 42;
  for (const char *l : bad) {
    TEST_ASSERT_FALSE_MESSAGE(dispParseTime(l, &keep), l);
    TEST_ASSERT_EQUAL_UINT32(42, keep.epoch);
  }
}

// ---- CTRL,ALM ------------------------------------------------------------------

void test_alarm_desc_round_trip_every_id_and_language(void)
{
  for (int lang = 0; lang < NUM_LANGUAGES; ++lang) {
    for (int id = ALARM_NONE; id < ALARM_COUNT; ++id) {
      char buf[ALARM_LINE_BUF_SIZE];
      const size_t n =
          hmiFormatAlarmDesc(buf, sizeof(buf), static_cast<AlarmId>(id), static_cast<Language>(lang));
      TEST_ASSERT_NOT_EQUAL(0, n);
      buf[n - 1]      = '\0';
      DispAlarmDesc d = {};
      TEST_ASSERT_TRUE_MESSAGE(dispParseAlarmDesc(buf, &d), buf);
      TEST_ASSERT_EQUAL_INT(id, d.id);
      char expect[ALARM_LINE_BUF_SIZE];
      snprintf(expect, sizeof(expect), "CTRL,ALM_DESC,%d,%s,%s", id, d.title, d.desc);
      TEST_ASSERT_EQUAL_STRING(buf, expect);
    }
  }
  DispAlarmDesc d = {};
  TEST_ASSERT_TRUE(dispParseAlarmDesc("CTRL,ALM_DESC,3,TITLE,Check it, then call", &d));
  TEST_ASSERT_EQUAL_STRING("Check it, then call", d.desc);
  TEST_ASSERT_FALSE(dispParseAlarmDesc("CTRL,ALM_DESC,99,T,D", &d));
  TEST_ASSERT_FALSE(dispParseAlarmDesc("CTRL,ALM_DESC,3", &d));
  TEST_ASSERT_FALSE(dispParseAlarmDesc("CTRL,ALM,3,T,D,1,2", &d));
}

void test_alarm_history_round_trip(void)
{
  for (int count = 0; count <= ALARM_HISTORY_CAPACITY; ++count) {
    for (int lang = 0; lang < NUM_LANGUAGES; ++lang) {
      AlarmHistoryEntry e[ALARM_HISTORY_CAPACITY] = {};
      for (int i = 0; i < count; ++i) {
        e[i].id           = static_cast<uint8_t>(ALARM_NONE + 1 + (i * 7) % (ALARM_COUNT - 1));
        e[i].priority     = static_cast<uint8_t>(i % 3);
        e[i].resolved     = static_cast<uint8_t>(i % 2);
        e[i].raisedEpoch  = 1797000000u + static_cast<uint32_t>(i) * 60u;
        e[i].clearedEpoch = (i % 2) ? e[i].raisedEpoch + 30u : 0u;
        e[i].limitCenti   = static_cast<int16_t>(i % 2 ? 3700 : -150);
        e[i].valueCenti   = static_cast<int16_t>(i % 2 ? 3812 : INT16_MIN);
      }
      char buf[ALARM_HISTORY_LINE_BUF_SIZE];
      const size_t n = hmiFormatAlarmHistory(buf, sizeof(buf), e, static_cast<size_t>(count),
                                             static_cast<Language>(lang));
      TEST_ASSERT_NOT_EQUAL(0, n);
      buf[n - 1]         = '\0';
      DispAlarmHistory h = {};
      TEST_ASSERT_TRUE_MESSAGE(dispParseAlarmHistory(buf, &h), buf);
      TEST_ASSERT_EQUAL_INT(count, h.count);
      for (int i = 0; i < count; ++i) {
        TEST_ASSERT_EQUAL_INT(e[i].id, h.entries[i].id);
        TEST_ASSERT_EQUAL_INT(e[i].priority, h.entries[i].priority);
        TEST_ASSERT_EQUAL(e[i].resolved != 0, h.entries[i].resolved);
        TEST_ASSERT_EQUAL_UINT32(e[i].raisedEpoch, h.entries[i].raised_epoch);
        TEST_ASSERT_EQUAL_UINT32(e[i].clearedEpoch, h.entries[i].cleared_epoch);
        TEST_ASSERT_EQUAL_INT(e[i].limitCenti, h.entries[i].limit_centi);
        TEST_ASSERT_EQUAL_INT(e[i].valueCenti, h.entries[i].value_centi);
        char title[ALARM_TITLE_MAX_CHARS + 1];
        snprintf(title, sizeof(title), "%s",
                 alarm_title_text(static_cast<AlarmId>(e[i].id), static_cast<Language>(lang)));
        TEST_ASSERT_EQUAL_STRING(title, h.entries[i].title);
      }
    }
  }
}

void test_alarm_history_malformed_lines_are_rejected(void)
{
  DispAlarmHistory h = {};
  TEST_ASSERT_TRUE(dispParseAlarmHistory("CTRL,ALM_HISTORY,0", &h));
  TEST_ASSERT_EQUAL_INT(0, h.count);
  // One entry announced, none sent; one too many fields; count over capacity.
  TEST_ASSERT_FALSE(dispParseAlarmHistory("CTRL,ALM_HISTORY,1", &h));
  TEST_ASSERT_FALSE(dispParseAlarmHistory("CTRL,ALM_HISTORY,1,3,2,0,1,0,0,0,AIR,x", &h));
  TEST_ASSERT_FALSE(dispParseAlarmHistory("CTRL,ALM_HISTORY,11", &h));
  // Id, priority and resolved out of range; an epoch with a sign.
  TEST_ASSERT_FALSE(dispParseAlarmHistory("CTRL,ALM_HISTORY,1,0,2,0,1,0,0,0,T", &h));
  TEST_ASSERT_FALSE(dispParseAlarmHistory("CTRL,ALM_HISTORY,1,3,3,0,1,0,0,0,T", &h));
  TEST_ASSERT_FALSE(dispParseAlarmHistory("CTRL,ALM_HISTORY,1,3,2,2,1,0,0,0,T", &h));
  TEST_ASSERT_FALSE(dispParseAlarmHistory("CTRL,ALM_HISTORY,1,3,2,0,-1,0,0,0,T", &h));
  TEST_ASSERT_TRUE(dispParseAlarmHistory("CTRL,ALM_HISTORY,1,3,2,0,1,0,0,0,T", &h));
}

void test_alarm_round_trip_every_id_and_language(void)
{
  for (int lang = 0; lang < NUM_LANGUAGES; ++lang) {
    for (int id = ALARM_NONE + 1; id < ALARM_COUNT; ++id) {
      for (int active = 0; active <= 1; ++active) {
        char buf[ALARM_LINE_BUF_SIZE];
        const size_t n = hmiFormatAlarm(buf, sizeof(buf), static_cast<AlarmId>(id), active != 0,
                                        static_cast<Language>(lang));
        TEST_ASSERT_NOT_EQUAL(0, n);
        buf[n - 1] = '\0'; // without the '\n'
        DispAlarm a = {};
        TEST_ASSERT_TRUE_MESSAGE(dispParseAlarm(buf, &a), buf);
        TEST_ASSERT_EQUAL_INT(id, a.id);
        TEST_ASSERT_EQUAL(active != 0, a.active);
        // The text fields are what the board wrote between the commas.
        char expect[ALARM_LINE_BUF_SIZE];
        snprintf(expect, sizeof(expect), "CTRL,ALM,%d,%s,%s,%d,%d", id, a.title, a.desc, active,
                 a.priority);
        TEST_ASSERT_EQUAL_STRING(buf, expect);
        // And each lands in its own field: the title as the board built it
        // (mark in front, cut to its field), the whole description, the
        // board's priority.
        char titled[ALARM_TITLE_MAX_CHARS + 1];
        snprintf(titled, sizeof(titled), "%s %s", alarm_priority_mark(static_cast<AlarmId>(id)),
                 alarm_title_text(static_cast<AlarmId>(id), static_cast<Language>(lang)));
        TEST_ASSERT_EQUAL_STRING(titled, a.title);
        char desc[ALARM_DESC_MAX_CHARS + 1];
        snprintf(desc, sizeof(desc), "%s",
                 alarm_action_text(static_cast<AlarmId>(id), static_cast<Language>(lang)));
        TEST_ASSERT_EQUAL_STRING(desc, a.desc);
        TEST_ASSERT_EQUAL_INT(alarm_priority(static_cast<AlarmId>(id)), a.priority);
      }
    }
  }
}

void test_alarm_with_commas_in_the_description(void)
{
  DispAlarm a = {};
  TEST_ASSERT_TRUE(dispParseAlarm("CTRL,ALM,5,!!! FAN FAILURE,Check the fan, the filter, and call,1,2", &a));
  TEST_ASSERT_EQUAL_INT(5, a.id);
  TEST_ASSERT_EQUAL_STRING("!!! FAN FAILURE", a.title);
  TEST_ASSERT_EQUAL_STRING("Check the fan, the filter, and call", a.desc);
  TEST_ASSERT_TRUE(a.active);
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_HIGH, a.priority);
  // A description ending in what looks like a field.
  TEST_ASSERT_TRUE(dispParseAlarm("CTRL,ALM,16,! HUMIDITY,Value, 1,0,0", &a));
  TEST_ASSERT_EQUAL_STRING("Value, 1", a.desc);
  TEST_ASSERT_FALSE(a.active);
  TEST_ASSERT_EQUAL_INT(ALARM_PRIORITY_LOW, a.priority);
  // An empty description is still a description.
  TEST_ASSERT_TRUE(dispParseAlarm("CTRL,ALM,9,!! LOW,,1,1", &a));
  TEST_ASSERT_EQUAL_STRING("", a.desc);
}

void test_alarm_malformed_lines_are_rejected(void)
{
  const std::string title_ok(ALARM_TITLE_MAX_CHARS, 'T');
  const std::string desc_ok(ALARM_DESC_MAX_CHARS, 'D');
  DispAlarm a = {};
  TEST_ASSERT_TRUE(dispParseAlarm(("CTRL,ALM,3," + title_ok + "," + desc_ok + ",1,2").c_str(), &a));
  TEST_ASSERT_EQUAL_size_t(ALARM_TITLE_MAX_CHARS, strlen(a.title));
  TEST_ASSERT_EQUAL_size_t(ALARM_DESC_MAX_CHARS, strlen(a.desc));

  const std::string too_long_title = "CTRL,ALM,3," + title_ok + "T," + desc_ok + ",1,2";
  const std::string too_long_desc  = "CTRL,ALM,3," + title_ok + "," + desc_ok + "D,1,2";
  const char *bad[] = {
      too_long_title.c_str(),
      too_long_desc.c_str(),
      "CTRL,ALM,0,T,D,1,2",      // ALARM_NONE is not an alarm
      "CTRL,ALM,23,T,D,1,2",     // ALARM_COUNT
      "CTRL,ALM,-1,T,D,1,2",
      "CTRL,ALM,3,T,D,2,2",      // active not 0/1
      "CTRL,ALM,3,T,D,1,3",      // priority out of range
      "CTRL,ALM,3,T,D,1,-1",
      "CTRL,ALM,3,T,D,1,",
      "CTRL,ALM,3,T,D,1",        // no priority (an older board)
      "CTRL,ALM,3,T,1,2",        // no description field
      "CTRL,ALM,3,T",
      "CTRL,ALM,3",
      "CTRL,ALM,x,T,D,1,2",
      "CTRL,ALM,3,T,D,1,2 ",
      "CTRL,ALMX,3,T,D,1,2",
      "CTRL,ALM_DESC,3,T,D",
  };
  DispAlarm keep = {};
  keep.id        = 99;
  for (const char *l : bad) {
    TEST_ASSERT_FALSE_MESSAGE(dispParseAlarm(l, &keep), l);
    TEST_ASSERT_EQUAL_INT(99, keep.id);
  }
}

// ---- What is safe to log ----------------------------------------------------------

void test_line_tag_keeps_no_fields(void)
{
  char tag[32];
  TEST_ASSERT_EQUAL_size_t(10, dispLineTag("CTRL,STATE,0,1,33.00", tag, sizeof(tag)));
  TEST_ASSERT_EQUAL_STRING("CTRL,STATE", tag);
  dispLineTag("CTRL,PROFILE,3,Maria Lopez,32", tag, sizeof(tag));
  TEST_ASSERT_EQUAL_STRING("CTRL,PROFILE", tag);
  dispLineTag("I (123) some log", tag, sizeof(tag));
  TEST_ASSERT_EQUAL_STRING("I (123) some log", tag);
  dispLineTag("CTRL,\"x\\y,1", tag, sizeof(tag));
  TEST_ASSERT_EQUAL_STRING("CTRL,?x?y", tag);
  char small[5];
  TEST_ASSERT_EQUAL_size_t(4, dispLineTag("CTRL,STATE,1", small, sizeof(small)));
  TEST_ASSERT_EQUAL_STRING("CTRL", small);
  TEST_ASSERT_EQUAL_size_t(0, dispLineTag("CTRL,STATE", tag, 0));
}

void test_net_line(void)
{
  uint8_t m = 99;
  TEST_ASSERT_TRUE(dispParseNet("CTRL,NET,6", &m));
  TEST_ASSERT_EQUAL(NET_MODEM_DENIED, m);
  TEST_ASSERT_TRUE(dispParseNet("CTRL,NET,0", &m));
  TEST_ASSERT_EQUAL(NET_MODEM_OFF, m);
  m = 5;
  TEST_ASSERT_FALSE(dispParseNet("CTRL,NET,9", &m));
  TEST_ASSERT_FALSE(dispParseNet("CTRL,NET,-1", &m));
  TEST_ASSERT_FALSE(dispParseNet("CTRL,NET,", &m));
  TEST_ASSERT_FALSE(dispParseNet("CTRL,NET,1,2", &m));
  TEST_ASSERT_FALSE(dispParseNet("CTRL,NETX,1", &m));
  TEST_ASSERT_EQUAL(5, m); // untouched when the line is refused
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_state_round_trip_with_the_board_writer);
  RUN_TEST(test_state_round_trip_at_the_edges);
  RUN_TEST(test_state_of_older_boards_takes_the_safe_defaults);
  RUN_TEST(test_state_malformed_lines_are_rejected);
  RUN_TEST(test_tel_and_its_sentinels);
  RUN_TEST(test_duty);
  RUN_TEST(test_time_and_its_epoch_range);
  RUN_TEST(test_alarm_round_trip_every_id_and_language);
  RUN_TEST(test_alarm_desc_round_trip_every_id_and_language);
  RUN_TEST(test_alarm_history_round_trip);
  RUN_TEST(test_alarm_history_malformed_lines_are_rejected);
  RUN_TEST(test_alarm_with_commas_in_the_description);
  RUN_TEST(test_alarm_malformed_lines_are_rejected);
  RUN_TEST(test_line_tag_keeps_no_fields);
  RUN_TEST(test_net_line);
  return UNITY_END();
}
