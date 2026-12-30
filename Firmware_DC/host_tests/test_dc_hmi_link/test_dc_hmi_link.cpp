// Link with the display (incunest_dc_hmi_link) and service hours
// (ServiceStore), step A3 of E1.2. Reference: parse_line() of
// Firmware/motherBoard/src/tasks/CommTask.cpp and Communication_Receiver() of
// src/main.cpp.
#include <unity.h>

#include <cstring>
#include <string>

#include "fake_kv_store.h"
#include "hmi_link.h"
#include "service_store.h"
#include "settings_keys.h"

using namespace settings_keys;
using T = FakeKvStore::Type;

void setUp(void) {}
void tearDown(void) {}

namespace {

// Applied state as a booted unit has it: settings of the bench V19.
DeviceSettings benchSettings()
{
  DeviceSettings s            = {};
  s.language                  = 1;
  s.controlMode               = 1;
  s.desiredControlTemperature = 34.8f;
  s.desiredControlHumidity    = 50;
  return s;
}

HmiCommand cmdOf(const char *line)
{
  HmiCommand c = {};
  TEST_ASSERT_TRUE_MESSAGE(hmiParseCommand(line, &c), line);
  return c;
}

} // namespace

// ---- Classification -----------------------------------------------------------

void test_heartbeat_counts_only_when_the_display_loop_moves(void)
{
  TEST_ASSERT_EQUAL(HmiLine::Heartbeat, hmiClassify("HMI,HB,42"));
  uint32_t n = 0;
  TEST_ASSERT_TRUE(hmiParseHeartbeat("HMI,HB,4294967295", &n));
  TEST_ASSERT_EQUAL_UINT32(4294967295u, n);
  TEST_ASSERT_FALSE(hmiParseHeartbeat("HMI,HB,4294967296", &n));
  TEST_ASSERT_FALSE(hmiParseHeartbeat("HMI,HB,", &n));
  TEST_ASSERT_FALSE(hmiParseHeartbeat("HMI,HB,-1", &n));
  TEST_ASSERT_FALSE(hmiParseHeartbeat("HMI,HB,1,2", &n));

  HmiAliveWatch w;
  TEST_ASSERT_TRUE(w.counts(HmiLine::Heartbeat, "HMI,HB,100"));  // the first one
  TEST_ASSERT_TRUE(w.counts(HmiLine::Heartbeat, "HMI,HB,180"));  // moved
  TEST_ASSERT_FALSE(w.counts(HmiLine::Heartbeat, "HMI,HB,180")); // interface hung
  TEST_ASSERT_FALSE(w.counts(HmiLine::Heartbeat, "HMI,HB,180"));
  TEST_ASSERT_FALSE(w.counts(HmiLine::Heartbeat, "HMI,HB,x"));   // damaged
  TEST_ASSERT_TRUE(w.counts(HmiLine::Heartbeat, "HMI,HB,0"));    // moved (wrapped, restarted)
  // Once the display beats, no other line counts (finding PRB-124): its
  // communication task sends them with the interface hung.
  TEST_ASSERT_FALSE(w.counts(HmiLine::AlmTest, "HMI,ALM_TEST"));
  TEST_ASSERT_FALSE(w.counts(HmiLine::ReqState, "HMI,REQ,STATE"));
  TEST_ASSERT_FALSE(w.counts(HmiLine::Command, "HMI,0,0,1,32,36,60,0,0,1,0"));
}

// Finding PRB-124: a display that has lost the state of the board asks for it
// every second instead of beating. That is not a display that works.
void test_asking_for_the_state_is_not_being_alive(void)
{
  HmiAliveWatch w;
  // A display that starts: everything counts until it beats.
  TEST_ASSERT_TRUE(w.counts(HmiLine::Boot, "HMI,BOOT,1,0"));
  TEST_ASSERT_TRUE(w.counts(HmiLine::ReqState, "HMI,REQ,STATE"));
  TEST_ASSERT_TRUE(w.counts(HmiLine::ReqState, "HMI,REQ,STATE"));
  TEST_ASSERT_TRUE(w.counts(HmiLine::UiReady, "HMI,UI_READY"));
  TEST_ASSERT_TRUE(w.counts(HmiLine::Heartbeat, "HMI,HB,40"));
  TEST_ASSERT_TRUE(w.counts(HmiLine::Heartbeat, "HMI,HB,95"));
  // It stops beating and asks for the state, again and again.
  for (int i = 0; i < 20; ++i) {
    TEST_ASSERT_FALSE(w.counts(HmiLine::ReqState, "HMI,REQ,STATE"));
  }
  // The state is back: it beats again.
  TEST_ASSERT_TRUE(w.counts(HmiLine::Heartbeat, "HMI,HB,2000"));

  // The display restarts: it is starting again, and everything counts until
  // its first heartbeat, whatever its count (it starts from 0).
  TEST_ASSERT_TRUE(w.counts(HmiLine::Boot, "HMI,BOOT,3,1"));
  TEST_ASSERT_TRUE(w.counts(HmiLine::ReqState, "HMI,REQ,STATE"));
  TEST_ASSERT_TRUE(w.counts(HmiLine::Heartbeat, "HMI,HB,2000"));
  TEST_ASSERT_FALSE(w.counts(HmiLine::ReqState, "HMI,REQ,STATE"));
}

// The board restarts with the display running: it sees no HMI,BOOT and no
// HMI,UI_READY, only heartbeats. The first one puts the watch on them.
void test_a_board_that_restarts_goes_by_the_heartbeat_at_once(void)
{
  HmiAliveWatch w;
  TEST_ASSERT_TRUE(w.counts(HmiLine::Heartbeat, "HMI,HB,7000"));
  TEST_ASSERT_FALSE(w.counts(HmiLine::ReqState, "HMI,REQ,STATE"));
  TEST_ASSERT_FALSE(w.counts(HmiLine::Heartbeat, "HMI,HB,7000")); // hung
  TEST_ASSERT_TRUE(w.counts(HmiLine::Heartbeat, "HMI,HB,7090"));
}

// A display whose interface never comes up: the state is known, so it beats,
// with a count that does not move. One heartbeat counts, the first.
void test_an_interface_that_never_comes_up_stops_counting(void)
{
  HmiAliveWatch w;
  TEST_ASSERT_TRUE(w.counts(HmiLine::Boot, "HMI,BOOT,1,0"));
  TEST_ASSERT_TRUE(w.counts(HmiLine::ReqState, "HMI,REQ,STATE"));
  TEST_ASSERT_TRUE(w.counts(HmiLine::Heartbeat, "HMI,HB,0"));
  for (int i = 0; i < 20; ++i) {
    TEST_ASSERT_FALSE(w.counts(HmiLine::Heartbeat, "HMI,HB,0"));
  }
}

void test_classify(void)
{
  TEST_ASSERT_EQUAL(HmiLine::Noise, hmiClassify("I (1234) UI: started"));
  TEST_ASSERT_EQUAL(HmiLine::Noise, hmiClassify("CTRL,TEL,1,2,3,0"));
  TEST_ASSERT_EQUAL(HmiLine::Command, hmiClassify("HMI,0,0,1,32.00,36.00,60,0,0,1,0"));
  TEST_ASSERT_EQUAL(HmiLine::Command, hmiClassify("HMI,-1,0,1,32,36,60,0,0,1"));
  TEST_ASSERT_EQUAL(HmiLine::UiReady, hmiClassify("HMI,UI_READY"));
  TEST_ASSERT_EQUAL(HmiLine::ReqState, hmiClassify("HMI,REQ,STATE"));
  TEST_ASSERT_EQUAL(HmiLine::Boot, hmiClassify("HMI,BOOT,1,7"));
  TEST_ASSERT_EQUAL(HmiLine::RestartAck, hmiClassify("HMI,RESTART_ACK"));
  TEST_ASSERT_EQUAL(HmiLine::RtcTime, hmiClassify("HMI,RTC_TIME,1797071400,4,1"));
  TEST_ASSERT_EQUAL(HmiLine::SetTime, hmiClassify("HMI,SET_TIME,2026,12,12,10,30,4"));
  TEST_ASSERT_EQUAL(HmiLine::ServiceReq, hmiClassify("HMI,SERVICE_REQ"));
  TEST_ASSERT_EQUAL(HmiLine::ServiceDone, hmiClassify("HMI,SERVICE_DONE,2"));
  TEST_ASSERT_EQUAL(HmiLine::Wifi, hmiClassify("HMI,WIFI,net,secret"));
  TEST_ASSERT_EQUAL(HmiLine::AlmSilence, hmiClassify("HMI,ALM_SILENCE,3,1"));
  TEST_ASSERT_EQUAL(HmiLine::AlmReset, hmiClassify("HMI,ALM_RESET,12"));
  TEST_ASSERT_EQUAL(HmiLine::AlmReset, hmiClassify("HMI,ALM_RESET"));
  TEST_ASSERT_EQUAL(HmiLine::AlmTest, hmiClassify("HMI,ALM_TEST"));
  TEST_ASSERT_EQUAL(HmiLine::AlmHistoryReq, hmiClassify("HMI,ALM_HISTORY_REQ"));
  TEST_ASSERT_EQUAL(HmiLine::AlmDescReq, hmiClassify("HMI,ALM_DESC_REQ,3"));
  TEST_ASSERT_EQUAL(HmiLine::Other, hmiClassify("HMI,FTEST,1"));
  TEST_ASSERT_EQUAL(HmiLine::Profile, hmiClassify("HMI,PROFILE_NEW,Ana,32"));
  TEST_ASSERT_EQUAL(HmiLine::Profile, hmiClassify("HMI,PROFILE_LIST_REQ"));
  TEST_ASSERT_EQUAL(HmiLine::Profile, hmiClassify("HMI,WEIGHT_HISTORY_REQ,3"));
  TEST_ASSERT_EQUAL(HmiLine::Other, hmiClassify("HMI,PROFILE"));
  TEST_ASSERT_EQUAL(HmiLine::Other, hmiClassify("HMI,UI_READY,extra"));
}

// ---- Command line (E12-A3-04, A3-05) ---------------------------------------------

void test_command_with_and_without_minutes(void)
{
  HmiCommand c = cmdOf("HMI,1,0,1,36.50,35.00,65,1,0,2,90");
  TEST_ASSERT_EQUAL_INT(1, c.actuation);
  TEST_ASSERT_EQUAL_INT(1, c.controlMode);
  TEST_ASSERT_EQUAL_DOUBLE(36.5, c.desiredAirTemperature);
  TEST_ASSERT_EQUAL_DOUBLE(35.0, c.desiredSkinTemperature);
  TEST_ASSERT_EQUAL_DOUBLE(65.0, c.desiredHumidity);
  TEST_ASSERT_EQUAL_INT(1, c.phototherapyMode);
  TEST_ASSERT_EQUAL_INT(2, c.language);
  TEST_ASSERT_EQUAL_INT(90, c.photoMinutesRemaining);

  c = cmdOf("HMI,0,0,1,32,36,60,0,0,1,0");
  TEST_ASSERT_EQUAL_INT(0, c.photoMinutesRemaining);
}

void test_malformed_command_is_dropped_whole(void)
{
  HmiCommand c = {};
  c.actuation  = 42;
  const char *bad[] = {
      "HMI,1,0,1,36.5,35,65,2,0,1,0",   // photo = 2
      "HMI,1,0,1,36.5,35,65,1,0,1,601", // photoMin above 600
      "HMI,1,0,1,36.5,35,65,1,0,1,-1",  // photoMin below 0
      "HMI,1,0,1,nan,35,65,0,0,1,0",    // not a number
      "HMI,1,0,1,36.5,inf,65,0,0,1,0",
      "HMI,1,0,1,36.5,35,65,0,0",       // 8 fields
      "HMI,1,0,x",
      // Findings PRB-122, PRB-123 and PRB-136: every field in its range, ten
      // fields, nothing after them.
      "HMI,1,0,1,36.5,35,65,0,0,1",           // nine fields: the last one was cut off
      "HMI,1,0,1,36.5,35,65,0,0,1,0,7",       // eleven
      "HMI,1,0,1,36.5,35,65,0,0,1,0HMI,HB,5", // another line glued to it
      "HMI,1,0,1,36.5,35,65,0,0,1,0 ",        // something after the last field
      "HMI,257,0,1,36.5,35,65,0,0,1,0",       // act: 257 is 1 in eight bits
      "HMI,4,0,1,36.5,35,65,0,0,1,0",
      "HMI,-1,0,1,36.5,35,65,0,0,1,0",
      "HMI,1,2,1,36.5,35,65,0,0,1,0",         // skinE
      "HMI,1,0,3,36.5,35,65,0,0,1,0",         // mode: one bit away from 1
      "HMI,1,0,7,36.5,35,65,0,0,1,0",
      "HMI,1,0,1,3600,35,65,0,0,1,0",         // set points the display cannot read back
      "HMI,1,0,1,36.5,-1,65,0,0,1,0",
      "HMI,1,0,1,36.5,35,600,0,0,1,0",
      "HMI,1,0,1,36.5,35,65,0,1,1,0",         // mute
      "HMI,1,0,1,36.5,35,65,0,0,-1,0",        // language
      "HMI,1,0,1,36.5,35,65,0,0,1,",          // empty field
      "HMI,1,0,1,,35,65,0,0,1,0",
      "HMI,1,0,1,36.5,35,65,0,0,1,99999999999999999999", // would overflow an int
      "HMI,1,0,1,1e1,35,65,0,0,1,0",          // exponent
      "HMI,1,0,1,0x24,35,65,0,0,1,0",         // hexadecimal
      "HMI,1,0,1, 36.5,35,65,0,0,1,0",        // space
      "HMI,+1,0,1,36.5,35,65,0,0,1,0",        // plus sign
      "HMI,1,0,1,36..5,35,65,0,0,1,0",
  };
  for (const char *line : bad) {
    TEST_ASSERT_FALSE_MESSAGE(hmiParseCommand(line, &c), line);
  }
  TEST_ASSERT_EQUAL_INT(42, c.actuation); // untouched
  TEST_ASSERT_TRUE(hmiParseCommand("HMI,1,0,1,36.5,35,65,1,0,1,600", &c));
  TEST_ASSERT_TRUE(hmiParseCommand("HMI,3,1,0,36.50,35.00,65,0,0,3,0\n", &c)); // as the display sends it
  TEST_ASSERT_TRUE(hmiParseCommand("HMI,0,0,0,0,0,0,0,0,0,0\r\n", &c));
  TEST_ASSERT_TRUE(hmiParseCommand("HMI,1,0,1,100,100,100,1,0,255,600", &c));
}

// ---- Other lines -------------------------------------------------------------------

void test_boot_line(void)
{
  int rst = 0, cnt = 0;
  TEST_ASSERT_TRUE(hmiParseBoot("HMI,BOOT,4,17", &rst, &cnt));
  TEST_ASSERT_EQUAL_INT(4, rst);
  TEST_ASSERT_EQUAL_INT(17, cnt);
  TEST_ASSERT_FALSE(hmiParseBoot("HMI,BOOT,4", &rst, &cnt));
}

void test_set_time(void)
{
  uint32_t epoch = 0;
  int tzq        = 99;
  // Finding PRB-93: the time typed is local, and its zone comes with it.
  TEST_ASSERT_TRUE(hmiParseSetTime("HMI,SET_TIME,2026,12,12,10,30,0", &epoch, &tzq));
  TEST_ASSERT_EQUAL_UINT32(1797071400u, epoch); // UTC+00:00: the same instant
  TEST_ASSERT_EQUAL_INT(0, tzq);
  TEST_ASSERT_TRUE(hmiParseSetTime("HMI,SET_TIME,2026,12,12,10,30,4", &epoch, &tzq));
  TEST_ASSERT_EQUAL_UINT32(1797071400u - 3600u, epoch); // 10:30 in UTC+01:00 is 09:30 UTC
  TEST_ASSERT_EQUAL_INT(4, tzq);
  TEST_ASSERT_TRUE(hmiParseSetTime("HMI,SET_TIME,2026,12,12,10,30,-14\n", &epoch, &tzq));
  TEST_ASSERT_EQUAL_UINT32(1797071400u + 14u * 900u, epoch); // UTC-03:30
  TEST_ASSERT_EQUAL_INT(-14, tzq);
  TEST_ASSERT_TRUE(hmiParseSetTime("HMI,SET_TIME,2026,12,12,10,30,23", &epoch, &tzq)); // UTC+05:45
  TEST_ASSERT_EQUAL_UINT32(1797071400u - 23u * 900u, epoch);

  TEST_ASSERT_TRUE(hmiParseSetTime("HMI,SET_TIME,2028,2,29,0,0,0", &epoch, &tzq)); // a leap year

  // Refused, and nothing is written.
  epoch = 7;
  tzq   = 99;
  const char *const bad[] = {
      "HMI,SET_TIME,2026,12,12,10,30",      // no zone: the order of before
      "HMI,SET_TIME,2026,12,12,10,30,",     // empty zone
      "HMI,SET_TIME,2026,12,12,10,30,57",   // beyond UTC+14:00
      "HMI,SET_TIME,2026,12,12,10,30,-49",  // beyond UTC-12:00
      "HMI,SET_TIME,2026,12,12,10,30,4,1",  // a seventh field
      "HMI,SET_TIME,2026,12,12,10,30,4x",
      "HMI,SET_TIME,2026,12,12,10,30,+4",
      "HMI,SET_TIME,2026,12,12,10,30, 4",
      "HMI,SET_TIME,2020,1,1,0,0,0",        // before 2021
      "HMI,SET_TIME,2026,13,1,0,0,0",
      "HMI,SET_TIME,2026,2,30,0,0,0",       // no such day
      "HMI,SET_TIME,2027,2,29,0,0,0",       // not a leap year
      "HMI,SET_TIME,2026,4,31,0,0,0",
      "HMI,SET_TIME,2026,12,12,24,0,0",
      "HMI,SET_TIME,2026,12,12,10,60,0",
      "HMI,SET_TIME,2026,12,12,10",
      "HMI,SET_TIME,2026,-1,12,10,30,0",
      "HMI,SET_TIME,2026,12,12,1e1,30,0",
      "HMI,SET_TIME,2021,1,1,0,0,56",       // the UTC instant falls before 2021
  };
  for (const char *line : bad) {
    TEST_ASSERT_FALSE_MESSAGE(hmiParseSetTime(line, &epoch, &tzq), line);
  }
  TEST_ASSERT_EQUAL_UINT32(7, epoch);
  TEST_ASSERT_EQUAL_INT(99, tzq);
}

void test_line_tag_keeps_no_fields(void)
{
  char tag[40];
  hmiLineTag("HMI,PROFILE_NEW,Ana Perez,32,1,1800", tag, sizeof(tag));
  TEST_ASSERT_EQUAL_STRING("HMI,PROFILE_NEW", tag);
  hmiLineTag("HMI,WIFI,net,secret", tag, sizeof(tag));
  TEST_ASSERT_EQUAL_STRING("HMI,WIFI", tag);
  hmiLineTag("HMI,ALM_TEST", tag, sizeof(tag));
  TEST_ASSERT_EQUAL_STRING("HMI,ALM_TEST", tag);
  hmiLineTag("HMI,\"x\\", tag, sizeof(tag));
  TEST_ASSERT_EQUAL_STRING("HMI,?x?", tag);
  char small[6];
  hmiLineTag("HMI,ALM_TEST", small, sizeof(small));
  TEST_ASSERT_EQUAL_STRING("HMI,A", small);
}

// ---- What a command does (Communication_Receiver) ------------------------------------

void test_starting_air_control_stores_like_the_current_firmware(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  const HmiApplyResult r =
      hmiApplyCommand(cmdOf("HMI,1,0,1,36.50,35.00,65,0,0,1,0"), false, &s, &p, kv);

  TEST_ASSERT_TRUE(r.actuationTurnedOn);
  TEST_ASSERT_TRUE(r.setpointChanged);
  TEST_ASSERT_FALSE(r.humidityChanged); // humidity control is off
  TEST_ASSERT_TRUE(s.temperatureControl);
  TEST_ASSERT_FALSE(s.humidityControl);
  TEST_ASSERT_EQUAL_FLOAT(36.5f, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_UINT8(50, s.desiredControlHumidity);

  TEST_ASSERT_TRUE(kv.has(NS_STATE, KEY_ACTUATION, T::U8));
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>(NS_STATE, KEY_ACTUATION));
  TEST_ASSERT_TRUE(kv.has(NS_CFG, KEY_CTRL_TEMP, T::Blob));
  TEST_ASSERT_EQUAL_FLOAT(36.5f, kv.floatOf(NS_CFG, KEY_CTRL_TEMP));
  TEST_ASSERT_TRUE(kv.has(NS_STATE, KEY_PHOTO_ACTIVE, T::U8));
  TEST_ASSERT_FALSE(kv.hasKey(NS_CFG, KEY_CTRL_HUM));
  TEST_ASSERT_FALSE(kv.hasKey(NS_CFG, KEY_CTRL_MODE)); // the mode did not change
  TEST_ASSERT_EQUAL_INT(3, kv.writes);
}

void test_an_out_of_range_setpoint_is_ignored(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  hmiApplyCommand(cmdOf("HMI,3,0,1,36.50,35.00,65,0,0,1,0"), false, &s, &p, kv);
  TEST_ASSERT_EQUAL_FLOAT(36.5f, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_UINT8(65, s.desiredControlHumidity);
  const int writes = kv.writes;

  // One wrong digit in air mode, and a humidity the cast cannot hold. The
  // parser no longer lets that humidity through (finding PRB-123): it is put
  // in by hand, the rule of hmiApplyCommand() stays as a second barrier.
  HmiCommand wrong      = cmdOf("HMI,3,0,1,96.50,35.00,65,0,0,1,0");
  wrong.desiredHumidity = 300.0;
  HmiApplyResult r      = hmiApplyCommand(wrong, false, &s, &p, kv);
  TEST_ASSERT_TRUE(r.setpointRejected);
  TEST_ASSERT_TRUE(r.humidityRejected);
  TEST_ASSERT_FALSE(r.setpointChanged);
  TEST_ASSERT_FALSE(r.humidityChanged);
  TEST_ASSERT_EQUAL_FLOAT(36.5f, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_UINT8(65, s.desiredControlHumidity);
  TEST_ASSERT_EQUAL_FLOAT(36.5f, kv.floatOf(NS_CFG, KEY_CTRL_TEMP));
  TEST_ASSERT_EQUAL_INT(writes, kv.writes);

  // Skin mode, below the window; a negative humidity (by hand, as above).
  wrong                 = cmdOf("HMI,3,1,0,36.50,25.00,65,0,0,1,0");
  wrong.desiredHumidity = -5.0;
  r                     = hmiApplyCommand(wrong, false, &s, &p, kv);
  TEST_ASSERT_TRUE(r.setpointRejected);
  TEST_ASSERT_TRUE(r.humidityRejected);
  TEST_ASSERT_EQUAL_FLOAT(36.5f, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_UINT8(65, s.desiredControlHumidity);

  // The edges of the window are accepted.
  r = hmiApplyCommand(cmdOf("HMI,3,0,1,39.00,35.00,100,0,0,1,0"), false, &s, &p, kv);
  TEST_ASSERT_FALSE(r.setpointRejected);
  TEST_ASSERT_FALSE(r.humidityRejected);
  TEST_ASSERT_EQUAL_FLOAT(39.0f, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_UINT8(100, s.desiredControlHumidity);
}

void test_the_repeated_command_writes_nothing(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  const HmiCommand c = cmdOf("HMI,3,0,1,36.50,35.00,65,1,0,1,0");
  hmiApplyCommand(c, false, &s, &p, kv);
  const int first = kv.writes;
  for (int i = 0; i < 10; i++) {
    const HmiApplyResult r = hmiApplyCommand(c, false, &s, &p, kv);
    TEST_ASSERT_FALSE(r.actuationTurnedOn);
    TEST_ASSERT_FALSE(r.setpointChanged);
  }
  TEST_ASSERT_EQUAL_INT(first, kv.writes);
}

void test_skin_mode_takes_the_skin_setpoint_and_stores_the_mode(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  const HmiApplyResult r =
      hmiApplyCommand(cmdOf("HMI,1,1,0,36.50,36.20,65,0,0,1,0"), false, &s, &p, kv);
  TEST_ASSERT_TRUE(r.modeChanged);
  TEST_ASSERT_EQUAL_UINT8(0, kv.valueOf<uint8_t>(NS_CFG, KEY_CTRL_MODE));
  TEST_ASSERT_EQUAL_FLOAT(36.2f, s.desiredControlTemperature);
}

// Findings PRB-03 and PRB-57: skin mode has its own window, 35 to 37.5.
void test_skin_mode_has_its_own_window(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  // The edges are accepted.
  HmiApplyResult r = hmiApplyCommand(cmdOf("HMI,1,1,0,36.50,35.00,65,0,0,1,0"), false, &s, &p, kv);
  TEST_ASSERT_FALSE(r.setpointRejected);
  TEST_ASSERT_EQUAL_FLOAT(35.0f, s.desiredControlTemperature);
  r = hmiApplyCommand(cmdOf("HMI,1,1,0,36.50,37.50,65,0,0,1,0"), false, &s, &p, kv);
  TEST_ASSERT_FALSE(r.setpointRejected);
  TEST_ASSERT_EQUAL_FLOAT(37.5f, s.desiredControlTemperature);
  const int writes = kv.writes;

  // Outside it, also what the air window would take: ignored, the one of
  // before stays and nothing is written.
  const char *const outside[] = {"HMI,1,1,0,36.50,37.60,65,0,0,1,0", "HMI,1,1,0,36.50,38.00,65,0,0,1,0",
                                 "HMI,1,1,0,36.50,39.00,65,0,0,1,0", "HMI,1,1,0,36.50,34.90,65,0,0,1,0",
                                 "HMI,1,1,0,36.50,30.00,65,0,0,1,0", "HMI,1,1,0,36.50,0.00,65,0,0,1,0"};
  for (const char *line : outside) {
    r = hmiApplyCommand(cmdOf(line), false, &s, &p, kv);
    TEST_ASSERT_TRUE_MESSAGE(r.setpointRejected, line);
    TEST_ASSERT_FALSE_MESSAGE(r.setpointChanged, line);
    TEST_ASSERT_EQUAL_FLOAT_MESSAGE(37.5f, s.desiredControlTemperature, line);
  }
  TEST_ASSERT_EQUAL_FLOAT(37.5f, kv.floatOf(NS_CFG, KEY_CTRL_TEMP));
  TEST_ASSERT_EQUAL_INT(writes, kv.writes);

  // The air window is still the air window.
  r = hmiApplyCommand(cmdOf("HMI,1,0,1,38.00,36.50,65,0,0,1,0"), false, &s, &p, kv);
  TEST_ASSERT_FALSE(r.setpointRejected);
  TEST_ASSERT_EQUAL_FLOAT(38.0f, s.desiredControlTemperature);
}

void test_a_new_mode_never_keeps_a_set_point_outside_its_window(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings(); // air, 34.8
  HmiPersisted p;
  // Skin ordered with a skin set point that is ignored: 34.8 is not a skin
  // set point, so skin takes its own default.
  HmiApplyResult r = hmiApplyCommand(cmdOf("HMI,1,1,0,34.80,38.20,65,0,0,1,0"), false, &s, &p, kv);
  TEST_ASSERT_TRUE(r.modeChanged);
  TEST_ASSERT_TRUE(r.setpointRejected);
  TEST_ASSERT_TRUE(r.setpointChanged);
  TEST_ASSERT_EQUAL_FLOAT(settings_defaults::kSkinSetpoint, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_FLOAT(settings_defaults::kSkinSetpoint, kv.floatOf(NS_CFG, KEY_CTRL_TEMP));

  // The same with the control off: the mode is stored, and with it a set
  // point of that mode.
  FakeKvStore kv2;
  s = benchSettings();
  HmiPersisted p2;
  r = hmiApplyCommand(cmdOf("HMI,0,1,0,34.80,36.00,65,0,0,1,0"), false, &s, &p2, kv2);
  TEST_ASSERT_TRUE(r.modeChanged);
  TEST_ASSERT_FALSE(r.setpointRejected);
  TEST_ASSERT_EQUAL_FLOAT(settings_defaults::kSkinSetpoint, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_FLOAT(settings_defaults::kSkinSetpoint, kv2.floatOf(NS_CFG, KEY_CTRL_TEMP));

  // Back to air with the control off: 36.5 is also an air set point, it stays.
  const int writes = kv2.writes;
  r = hmiApplyCommand(cmdOf("HMI,0,0,1,34.80,36.00,65,0,0,1,0"), false, &s, &p2, kv2);
  TEST_ASSERT_TRUE(r.modeChanged);
  TEST_ASSERT_FALSE(r.setpointChanged);
  TEST_ASSERT_EQUAL_FLOAT(settings_defaults::kSkinSetpoint, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_INT(writes + 1, kv2.writes); // the mode

  // Skin to air with the control running and an air set point that is
  // refused: the skin set point of before is inside the window of air, so it
  // stays as the air set point (SWR-04, review of 2026-12-26). Not the default
  // of air.
  FakeKvStore kv3;
  s                           = benchSettings();
  s.controlMode               = 0;
  s.temperatureControl        = true;
  s.desiredControlTemperature = 37.0f;
  HmiPersisted p3;
  HmiCommand to_air        = cmdOf("HMI,1,0,1,34.80,36.00,65,0,0,1,0");
  to_air.desiredAirTemperature = 45.0;
  r = hmiApplyCommand(to_air, false, &s, &p3, kv3);
  TEST_ASSERT_TRUE(r.modeChanged);
  TEST_ASSERT_TRUE(r.setpointRejected);
  TEST_ASSERT_FALSE(r.setpointChanged);
  TEST_ASSERT_EQUAL_FLOAT(37.0f, s.desiredControlTemperature);
}

void test_humidity_is_stored_only_under_humidity_control(void)
{
  const struct {
    const char *line;
    bool temp;
    bool hum;
  } cases[] = {
      {"HMI,0,0,1,36,35,70,0,0,1,0", false, false},
      {"HMI,1,0,1,36,35,70,0,0,1,0", true, false},
      {"HMI,2,0,1,36,35,70,0,0,1,0", false, true},
      {"HMI,3,0,1,36,35,70,0,0,1,0", true, true},
  };
  for (const auto &c : cases) {
    FakeKvStore kv;
    DeviceSettings s = benchSettings();
    HmiPersisted p;
    hmiApplyCommand(cmdOf(c.line), false, &s, &p, kv);
    TEST_ASSERT_EQUAL_MESSAGE(c.temp, s.temperatureControl, c.line);
    TEST_ASSERT_EQUAL_MESSAGE(c.hum, s.humidityControl, c.line);
    TEST_ASSERT_EQUAL_MESSAGE(c.hum, kv.hasKey(NS_CFG, KEY_CTRL_HUM), c.line);
    TEST_ASSERT_EQUAL_MESSAGE(c.temp, kv.hasKey(NS_CFG, KEY_CTRL_TEMP), c.line);
  }
}

void test_fraction_of_humidity_is_dropped(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  hmiApplyCommand(cmdOf("HMI,2,0,1,36,35,65.7,0,0,1,0"), false, &s, &p, kv);
  TEST_ASSERT_EQUAL_UINT8(65, kv.valueOf<uint8_t>(NS_CFG, KEY_CTRL_HUM));
}

void test_a_wiring_alarm_keeps_temperature_control_off(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  hmiApplyCommand(cmdOf("HMI,3,0,1,36,35,70,0,0,1,0"), true, &s, &p, kv);
  TEST_ASSERT_FALSE(s.temperatureControl);
  TEST_ASSERT_TRUE(s.humidityControl);
  TEST_ASSERT_FALSE(kv.hasKey(NS_CFG, KEY_CTRL_TEMP));
}

// Finding A-01 of the audit of 2026-12-26: an order that comes during a
// blocking alarm must not leave the temperature control off once the alarm
// is over. No new order comes: the display only sends when it is touched.
void test_the_temperature_control_comes_back_when_the_blocking_alarm_ends(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  const HmiCommand order = cmdOf("HMI,3,0,1,36,35,70,0,0,1,0");
  hmiApplyCommand(order, true, &s, &p, kv);
  TEST_ASSERT_FALSE(s.temperatureControl);

  // The alarm goes on: nothing changes, and nothing is reported as a change.
  TEST_ASSERT_FALSE(hmiReviewTemperatureBlock(order, true, &s, kv));
  TEST_ASSERT_FALSE(s.temperatureControl);

  // The alarm is over: the control is back, with the set point of the order.
  TEST_ASSERT_TRUE(hmiReviewTemperatureBlock(order, false, &s, kv));
  TEST_ASSERT_TRUE(s.temperatureControl);
  TEST_ASSERT_TRUE(s.humidityControl);
  TEST_ASSERT_EQUAL_FLOAT(36.0f, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_FLOAT(36.0f, kv.floatOf(NS_CFG, KEY_CTRL_TEMP));
  TEST_ASSERT_FALSE(hmiReviewTemperatureBlock(order, false, &s, kv));
}

// The same review holds a running control off while the alarm lasts, with no
// order at all, as an order repeated every second did in the current firmware.
void test_a_blocking_alarm_holds_a_running_temperature_control_off(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  const HmiCommand order = cmdOf("HMI,1,0,1,36,35,70,0,0,1,0");
  hmiApplyCommand(order, false, &s, &p, kv);
  TEST_ASSERT_TRUE(s.temperatureControl);

  TEST_ASSERT_TRUE(hmiReviewTemperatureBlock(order, true, &s, kv));
  TEST_ASSERT_FALSE(s.temperatureControl);
  TEST_ASSERT_EQUAL_UINT8(actuation::kTemperature, s.actuation); // the order stays
  TEST_ASSERT_TRUE(hmiReviewTemperatureBlock(order, false, &s, kv));
  TEST_ASSERT_TRUE(s.temperatureControl);
}

// It never switches on what was not ordered, and a set point out of range in
// the last order is not taken when the control comes back.
void test_the_review_of_the_block_only_brings_back_what_was_ordered(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  const HmiCommand humidity_only = cmdOf("HMI,2,0,1,36,35,70,0,0,1,0");
  hmiApplyCommand(humidity_only, true, &s, &p, kv);
  TEST_ASSERT_FALSE(hmiReviewTemperatureBlock(humidity_only, false, &s, kv));
  TEST_ASSERT_FALSE(s.temperatureControl);

  const HmiCommand off = cmdOf("HMI,0,0,1,36,35,70,0,0,1,0");
  hmiApplyCommand(off, false, &s, &p, kv);
  TEST_ASSERT_FALSE(hmiReviewTemperatureBlock(off, false, &s, kv));
  TEST_ASSERT_FALSE(s.temperatureControl);

  const HmiCommand wrong = cmdOf("HMI,1,0,1,96,35,70,0,0,1,0");
  hmiApplyCommand(wrong, true, &s, &p, kv);
  TEST_ASSERT_TRUE(hmiReviewTemperatureBlock(wrong, false, &s, kv));
  TEST_ASSERT_TRUE(s.temperatureControl);
  TEST_ASSERT_EQUAL_FLOAT(34.8f, s.desiredControlTemperature);
}

// Finding PRB-78: a cold start with a therapy stored as running.
void test_a_cold_start_with_a_therapy_stored_is_an_interrupted_therapy(void)
{
  DeviceSettings s = benchSettings();
  s.actuation      = 0;
  TEST_ASSERT_FALSE(hmiTherapyInterrupted(s, false, false)); // nothing was running
  TEST_ASSERT_TRUE(hmiTherapyInterrupted(s, false, true));   // the phototherapy was
  for (uint8_t act : {1, 2, 3}) {
    s.actuation = act;
    TEST_ASSERT_TRUE(hmiTherapyInterrupted(s, false, false));
    // A reset that restores resumes it: nothing was interrupted.
    TEST_ASSERT_FALSE(hmiTherapyInterrupted(s, true, false));
  }
  s.actuation = 200; // not an order
  TEST_ASSERT_FALSE(hmiTherapyInterrupted(s, false, false));
}

// The notice over with no order in this session: the store forgets the order
// of before, so that the next cold start does not tell it again.
void test_the_stored_order_is_dropped_when_the_notice_is_over(void)
{
  FakeKvStore kv;
  kv.putU8(NS_STATE, KEY_ACTUATION, 3);
  kv.putU8(NS_STATE, KEY_PHOTO_ACTIVE, 1);
  DeviceSettings s = benchSettings();
  s.actuation      = 3;     // as read from the store
  s.phototherapy   = false; // not resumed after a cold start
  HmiPersisted p;
  hmiStoreSessionOrder(hmiColdStartCommand(s), &s, &p, kv);
  TEST_ASSERT_EQUAL_UINT8(0, s.actuation);
  TEST_ASSERT_EQUAL_UINT8(0, kv.valueOf<uint8_t>(NS_STATE, KEY_ACTUATION));
  TEST_ASSERT_EQUAL_UINT8(0, kv.valueOf<uint8_t>(NS_STATE, KEY_PHOTO_ACTIVE));
}

// The notice over because a therapy was ordered on: the order of this session
// is already what is stored, and nothing is written again.
void test_the_order_of_this_session_stays_when_the_notice_is_over(void)
{
  FakeKvStore kv;
  kv.putU8(NS_STATE, KEY_ACTUATION, 3);
  DeviceSettings s = benchSettings();
  s.actuation      = 3;
  HmiPersisted p;
  const HmiCommand order = cmdOf("HMI,1,0,1,36,35,70,0,0,1,0");
  hmiApplyCommand(order, false, &s, &p, kv);
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>(NS_STATE, KEY_ACTUATION));
  const int writes = kv.writes;
  hmiStoreSessionOrder(order, &s, &p, kv);
  TEST_ASSERT_EQUAL_INT(writes, kv.writes);
  TEST_ASSERT_EQUAL_UINT8(1, s.actuation);
  TEST_ASSERT_TRUE(s.temperatureControl);
}

// Finding PRB-128: an order to switch off whose write fails is not taken as
// stored, and is written as soon as the store works again.
void test_an_order_whose_write_failed_is_stored_later(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  hmiApplyCommand(cmdOf("HMI,1,0,1,36,35,70,1,0,1,0"), false, &s, &p, kv);
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>(NS_STATE, KEY_ACTUATION));
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>(NS_STATE, KEY_PHOTO_ACTIVE));
  TEST_ASSERT_TRUE(hmiStorePending(s, &p, kv)); // nothing pending
  const int writes = kv.writes;
  TEST_ASSERT_TRUE(hmiStorePending(s, &p, kv));
  TEST_ASSERT_EQUAL_INT(writes, kv.writes); // and nothing written

  kv.fail_writes = true;
  hmiApplyCommand(cmdOf("HMI,0,0,1,36,35,70,0,0,1,0"), false, &s, &p, kv);
  TEST_ASSERT_FALSE(s.temperatureControl); // applied all the same
  TEST_ASSERT_FALSE(s.phototherapy);
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>(NS_STATE, KEY_ACTUATION)); // still ON in the store
  TEST_ASSERT_TRUE(p.retry);
  TEST_ASSERT_FALSE(hmiStorePending(s, &p, kv)); // the store still fails
  TEST_ASSERT_TRUE(p.retry);

  kv.fail_writes = false;
  TEST_ASSERT_TRUE(hmiStorePending(s, &p, kv));
  TEST_ASSERT_EQUAL_UINT8(0, kv.valueOf<uint8_t>(NS_STATE, KEY_ACTUATION));
  TEST_ASSERT_EQUAL_UINT8(0, kv.valueOf<uint8_t>(NS_STATE, KEY_PHOTO_ACTIVE));
  TEST_ASSERT_FALSE(p.retry);
}

// After a cold start the settings still hold the order of before the unit
// was switched off, and the control is off. The review must not take that
// stored order for an order.
void test_the_review_of_the_block_switches_nothing_on_after_a_cold_start(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  s.actuation      = actuation::kTempAndHumidity; // as stored
  const HmiCommand none = hmiColdStartCommand(s);
  TEST_ASSERT_FALSE(hmiReviewTemperatureBlock(none, false, &s, kv));
  TEST_ASSERT_FALSE(s.temperatureControl);
  TEST_ASSERT_FALSE(hmiReviewTemperatureBlock(none, true, &s, kv));
  TEST_ASSERT_FALSE(s.temperatureControl);
}

// Second review of PR #62: the first command of the display that comes
// already on after a cold start opens the stabilisation window; after a reset
// that resumes the temperature control it does not.
void test_first_command_already_on_after_a_cold_start_opens_the_window(void)
{
  FakeKvStore kv;
  HmiPersisted persisted;
  HmiCommand on = {};
  on.actuation  = actuation::kTemperature;
  on.controlMode = 1;
  on.desiredAirTemperature = 34.8;
  on.language = 1;

  // Cold start: the temperature control was stored on, nothing runs.
  DeviceSettings s     = benchSettings();
  s.actuation          = actuation::kTemperature;
  s.temperatureControl = false;
  TEST_ASSERT_EQUAL_INT(actuation::kOff, hmiResumedActuation(s));
  s.actuation = static_cast<uint8_t>(hmiResumedActuation(s));
  TEST_ASSERT_TRUE(hmiApplyCommand(on, false, &s, &persisted, kv).actuationTurnedOn);

  // Humidity alone was running: not resumed, so off as well.
  DeviceSettings h = benchSettings();
  h.actuation       = actuation::kHumidity;
  h.humidityControl = true;
  TEST_ASSERT_EQUAL_INT(actuation::kOff, hmiResumedActuation(h));

  // A reset that resumes the temperature control: it goes on, no new window.
  DeviceSettings r     = benchSettings();
  r.actuation          = actuation::kTempAndHumidity;
  r.temperatureControl = true;
  TEST_ASSERT_EQUAL_INT(actuation::kTemperature, hmiResumedActuation(r));
  r.actuation = static_cast<uint8_t>(hmiResumedActuation(r));
  TEST_ASSERT_FALSE(hmiApplyCommand(on, false, &r, &persisted, kv).actuationTurnedOn);
}

// Finding PRB-89: the echo before the first command of the display.
void test_cold_start_echo_carries_the_stored_mode(void)
{
  DeviceSettings s = benchSettings();
  s.controlMode    = 1;
  HmiCommand c     = hmiColdStartCommand(s);
  TEST_ASSERT_EQUAL_INT(0, c.actuation);
  TEST_ASSERT_EQUAL_INT(1, c.controlMode);
  TEST_ASSERT_EQUAL_INT(0, c.phototherapyMode);
  TEST_ASSERT_EQUAL_INT(1, c.language);
  // Finding PRB-139: the set points last used go with it, for the display to
  // propose them. Only the temperature one of the mode in use is stored.
  TEST_ASSERT_EQUAL_FLOAT(34.8f, static_cast<float>(c.desiredAirTemperature));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, static_cast<float>(c.desiredSkinTemperature));
  TEST_ASSERT_EQUAL_FLOAT(50.0f, static_cast<float>(c.desiredHumidity));

  s.controlMode               = 0;
  s.desiredControlTemperature = 36.5f;
  c                           = hmiColdStartCommand(s);
  TEST_ASSERT_EQUAL_INT(0, c.actuation);
  TEST_ASSERT_EQUAL_INT(0, c.controlMode);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, static_cast<float>(c.desiredAirTemperature));
  TEST_ASSERT_EQUAL_FLOAT(36.5f, static_cast<float>(c.desiredSkinTemperature));

  // A command of the display built from that echo (same mode, all off) does
  // not touch the stored mode. With the air echo of before it stored air.
  FakeKvStore kv;
  HmiPersisted p            = {};
  const HmiApplyResult same = hmiApplyCommand(c, false, &s, &p, kv);
  TEST_ASSERT_FALSE(same.modeChanged);
  TEST_ASSERT_EQUAL_UINT8(0, s.controlMode);
  HmiCommand air  = c;
  air.controlMode = 1;
  TEST_ASSERT_TRUE(hmiApplyCommand(air, false, &s, &p, kv).modeChanged);
}

// Finding PRB-139: the set points of the cold start echo are only a proposal.
// Nothing goes on with them, and an order with the control off stores none.
void test_cold_start_set_points_switch_nothing_on(void)
{
  DeviceSettings s      = benchSettings();
  const HmiCommand echo = hmiColdStartCommand(s);
  FakeKvStore kv;
  HmiPersisted p = {};

  // The review of every turn: the order of this session is "off".
  TEST_ASSERT_FALSE(hmiReviewTemperatureBlock(echo, false, &s, kv));
  TEST_ASSERT_FALSE(s.temperatureControl);

  // The display sends the echo back with another air set point, control off:
  // the stored one stays.
  HmiCommand back            = echo;
  back.desiredAirTemperature = 36.0;
  const HmiApplyResult r     = hmiApplyCommand(back, false, &s, &p, kv);
  TEST_ASSERT_FALSE(r.actuationTurnedOn);
  TEST_ASSERT_FALSE(r.setpointChanged);
  TEST_ASSERT_FALSE(s.temperatureControl);
  TEST_ASSERT_FALSE(s.humidityControl);
  TEST_ASSERT_EQUAL_FLOAT(34.8f, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_UINT8(50, s.desiredControlHumidity);
}

void test_resume_command_after_a_reset_that_restores(void)
{
  HmiCommand c = {};
  // Nothing was running, or the reset does not restore: nothing resumed.
  DeviceSettings s = benchSettings();
  TEST_ASSERT_FALSE(hmiResumeCommand(s, &c));

  // Air mode: the stored set point goes to the air field, the skin one stays 0.
  s.actuation          = 1;
  s.temperatureControl = true;
  TEST_ASSERT_TRUE(hmiResumeCommand(s, &c));
  TEST_ASSERT_EQUAL_INT(1, c.actuation);
  TEST_ASSERT_EQUAL_INT(1, c.controlMode);
  TEST_ASSERT_EQUAL_INT(0, c.skinModeEnabled);
  TEST_ASSERT_EQUAL_FLOAT(34.8f, static_cast<float>(c.desiredAirTemperature));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, static_cast<float>(c.desiredSkinTemperature));
  TEST_ASSERT_EQUAL_INT(1, c.language);
  TEST_ASSERT_EQUAL_INT(0, c.phototherapyMode);

  // Skin mode, with humidity too: only the temperature is resumed in this stage.
  s.actuation                 = 3;
  s.humidityControl           = true;
  s.controlMode               = 0;
  s.desiredControlTemperature = 36.5f;
  TEST_ASSERT_TRUE(hmiResumeCommand(s, &c));
  TEST_ASSERT_EQUAL_INT(1, c.actuation);
  TEST_ASSERT_EQUAL_INT(0, c.controlMode);
  TEST_ASSERT_EQUAL_INT(1, c.skinModeEnabled);
  TEST_ASSERT_EQUAL_FLOAT(36.5f, static_cast<float>(c.desiredSkinTemperature));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, static_cast<float>(c.desiredAirTemperature));

  // The resumed command, applied as one of the display, changes nothing.
  FakeKvStore kv;
  HmiPersisted p     = {};
  p.actuation        = 1;
  DeviceSettings a   = benchSettings();
  a.actuation        = 1;
  a.temperatureControl = true;
  TEST_ASSERT_TRUE(hmiResumeCommand(a, &c));
  const HmiApplyResult r = hmiApplyCommand(c, false, &a, &p, kv);
  TEST_ASSERT_FALSE(r.actuationTurnedOn);
  TEST_ASSERT_FALSE(r.modeChanged);
  TEST_ASSERT_FALSE(r.setpointChanged);
  TEST_ASSERT_TRUE(a.temperatureControl);
}
void test_phototherapy_order_and_language(void)
{
  FakeKvStore kv;
  DeviceSettings s = benchSettings();
  HmiPersisted p;
  HmiApplyResult r = hmiApplyCommand(cmdOf("HMI,0,0,1,36,35,70,1,0,3,30"), false, &s, &p, kv);
  TEST_ASSERT_TRUE(s.phototherapy);
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>(NS_STATE, KEY_PHOTO_ACTIVE));
  TEST_ASSERT_TRUE(r.languageChanged);
  TEST_ASSERT_EQUAL_UINT8(3, s.language);
  TEST_ASSERT_FALSE(kv.hasKey(NS_CFG, KEY_LANG)); // not stored, as today

  r = hmiApplyCommand(cmdOf("HMI,0,0,1,36,35,70,0,0,3,0"), false, &s, &p, kv);
  TEST_ASSERT_FALSE(s.phototherapy);
  TEST_ASSERT_EQUAL_UINT8(0, kv.valueOf<uint8_t>(NS_STATE, KEY_PHOTO_ACTIVE));
  TEST_ASSERT_FALSE(r.languageChanged);

  // A language that is not one is not adopted; the rest of the line is.
  // (-1 no longer reaches here: the parser takes 0 to 255, finding PRB-123.)
  for (const char *line : {"HMI,0,0,1,36,35,70,1,0,4,30", "HMI,0,0,1,36,35,70,1,0,200,30",
                           "HMI,0,0,1,36,35,70,1,0,255,30"}) {
    s.phototherapy = false;
    r = hmiApplyCommand(cmdOf(line), false, &s, &p, kv);
    TEST_ASSERT_FALSE_MESSAGE(r.languageChanged, line);
    TEST_ASSERT_EQUAL_UINT8_MESSAGE(3, s.language, line);
    TEST_ASSERT_TRUE_MESSAGE(s.phototherapy, line);
  }
}

// ---- CTRL,STATE (E12-A3-01) -----------------------------------------------------------

void test_state_line(void)
{
  HmiStateFields f = {};
  f.controlMode    = 1;
  f.airSetpoint    = 36.5;
  f.skinSetpoint   = 36.0;
  f.humiditySetpoint = 60;
  f.serialNumber   = 317;
  f.hwNumber       = 19;
  f.hwRevision     = 'A';
  f.fwVersion      = "DC-0.1.0";
  f.language       = 1;
  f.skinProbeState = 2;
  f.alarmTest      = 255;
  f.linkBars       = -1;
  f.activeSeq      = 12;
  char buf[256];
  const size_t n = hmiFormatState(buf, sizeof(buf), f);
  TEST_ASSERT_EQUAL_STRING(
      "CTRL,STATE,0,1,36.50,36.00,60,0,0,317,19,A,DC-0.1.0,0,0,0,0.00,1,2,0x0,0x0,255,0,-1,0x0,12\n",
      buf);
  TEST_ASSERT_EQUAL_size_t(strlen(buf), n);
  int commas = 0;
  for (const char *c = buf; *c; c++) {
    commas += (*c == ',');
  }
  TEST_ASSERT_EQUAL_INT(1 + 24, commas); // "CTRL,STATE" and 24 fields
  char small[40];
  TEST_ASSERT_EQUAL_size_t(0, hmiFormatState(small, sizeof(small), f));

  // Every field at its widest still fits the buffer of the communication task.
  f.actuation = 3;
  f.airSetpoint = f.skinSetpoint = 39.99;
  f.humiditySetpoint = 100;
  f.phototherapy = f.audioSilenced = 1;
  f.serialNumber  = 2147483647L;
  f.fwVersion     = "DC-123456789012345";
  f.alarmCount    = 31;
  f.commStatus    = 3;
  f.photoTimeRemaining = 600.59;
  f.alarmBitmask = f.silencedBitmask = f.latchedBitmask = 0xFFFFFFFFu;
  f.silenceLeftS = 600;
  f.linkBars     = -1;
  f.activeSeq    = 4294967295u;
  TEST_ASSERT_LESS_THAN_size_t(sizeof(buf) - 16, hmiFormatState(buf, sizeof(buf), f));
  TEST_ASSERT_GREATER_THAN_size_t(0, hmiFormatState(buf, sizeof(buf), f));
}

// ---- Service hours (E12-A3-14) ---------------------------------------------------------

void test_service_hours(void)
{
  FakeKvStore kv;
  kv.putFloat(NS_RT, KEY_SVC_BASE_HEATER, 100.0f);
  DeviceSettings s     = {};
  s.heaterActiveTime   = 350.6f;
  s.fanActiveTime      = 20.0f;
  ServiceStore store;
  store.load(kv);
  TEST_ASSERT_EQUAL_FLOAT(100.0f, store.base(SVC_HEATER));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, store.base(SVC_FAN));

  ServiceReport rep = {};
  store.buildReport(s, &rep);
  TEST_ASSERT_EQUAL_UINT8(SVC_COUNT, rep.n);
  TEST_ASSERT_EQUAL_UINT32(250, rep.entry[SVC_HEATER].hours);
  TEST_ASSERT_EQUAL_UINT32(20, rep.entry[SVC_FAN].hours);
  TEST_ASSERT_EQUAL_UINT32(350, rep.entry[SVC_HEATER].lifeH); // the total (PRB-95)

  TEST_ASSERT_TRUE(store.markDone(kv, SVC_HEATER, s, 1797071400u));
  TEST_ASSERT_TRUE(kv.has(NS_RT, KEY_SVC_BASE_HEATER, T::Blob));
  TEST_ASSERT_EQUAL_FLOAT(350.6f, kv.floatOf(NS_RT, KEY_SVC_BASE_HEATER));
  TEST_ASSERT_TRUE(kv.has(NS_RT, KEY_SVC_EPOCH_HEATER, T::U32));
  TEST_ASSERT_EQUAL_UINT32(1797071400u, kv.valueOf<uint32_t>(NS_RT, KEY_SVC_EPOCH_HEATER));
  store.buildReport(s, &rep);
  TEST_ASSERT_EQUAL_UINT32(0, rep.entry[SVC_HEATER].hours);
  // The service noted moves the note, not the total.
  TEST_ASSERT_EQUAL_UINT32(350, rep.entry[SVC_HEATER].lifeH);

  const int before = kv.writes;
  TEST_ASSERT_FALSE(store.markDone(kv, SVC_COUNT, s, 1797071400u));
  TEST_ASSERT_EQUAL_INT(before, kv.writes);
}

// CTRL,BATT (block B5): the line and when it goes out. state 1 = discharging,
// 2 = charging, 3 = full.
void test_battery_line(void)
{
  const uint32_t r = (2u << 16) | (3u << 8) | 62u; // charging, 3 bars, 62 %
  char line[32];
  TEST_ASSERT_EQUAL_size_t(17, hmiFormatBatt(line, sizeof(line), r));
  TEST_ASSERT_EQUAL_STRING("CTRL,BATT,2,3,62\n", line);
  TEST_ASSERT_EQUAL_size_t(0, hmiFormatBatt(line, 10, r));
  char longest[26];
  TEST_ASSERT_EQUAL_size_t(18, hmiFormatBatt(longest, sizeof(longest), (3u << 16) | (4u << 8) | 100u));
  TEST_ASSERT_EQUAL_STRING("CTRL,BATT,3,4,100\n", longest);

  HmiBattSent sent = {};
  // Unknown state: nothing, ever.
  TEST_ASSERT_FALSE(hmiBattDue(sent, 0, true, 100000));
  // The first known one at once.
  TEST_ASSERT_TRUE(hmiBattDue(sent, r, false, 1000));
  sent = HmiBattSent{r, 1000, true};
  // The same, or one point less: not until the period is over.
  TEST_ASSERT_FALSE(hmiBattDue(sent, r, false, 5999));
  TEST_ASSERT_FALSE(hmiBattDue(sent, r - 1, false, 2000));
  TEST_ASSERT_TRUE(hmiBattDue(sent, r, false, 6000));
  // Bars or state changed, or the display asks: at once.
  TEST_ASSERT_TRUE(hmiBattDue(sent, (2u << 16) | (2u << 8) | 49u, false, 1200));
  TEST_ASSERT_TRUE(hmiBattDue(sent, (1u << 16) | (3u << 8) | 62u, false, 1200));
  TEST_ASSERT_TRUE(hmiBattDue(sent, r, true, 1200));
}

void test_net_line(void)
{
  char buf[16];
  TEST_ASSERT_EQUAL(11, static_cast<int>(hmiFormatNet(buf, sizeof(buf), 6)));
  TEST_ASSERT_EQUAL_STRING("CTRL,NET,6\n", buf);
  TEST_ASSERT_EQUAL(0, static_cast<int>(hmiFormatNet(buf, 8, 6)));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_battery_line);
  RUN_TEST(test_classify);
  RUN_TEST(test_heartbeat_counts_only_when_the_display_loop_moves);
  RUN_TEST(test_asking_for_the_state_is_not_being_alive);
  RUN_TEST(test_a_board_that_restarts_goes_by_the_heartbeat_at_once);
  RUN_TEST(test_an_interface_that_never_comes_up_stops_counting);
  RUN_TEST(test_command_with_and_without_minutes);
  RUN_TEST(test_malformed_command_is_dropped_whole);
  RUN_TEST(test_boot_line);
  RUN_TEST(test_set_time);
  RUN_TEST(test_line_tag_keeps_no_fields);
  RUN_TEST(test_starting_air_control_stores_like_the_current_firmware);
  RUN_TEST(test_an_out_of_range_setpoint_is_ignored);
  RUN_TEST(test_the_repeated_command_writes_nothing);
  RUN_TEST(test_skin_mode_takes_the_skin_setpoint_and_stores_the_mode);
  RUN_TEST(test_skin_mode_has_its_own_window);
  RUN_TEST(test_a_new_mode_never_keeps_a_set_point_outside_its_window);
  RUN_TEST(test_humidity_is_stored_only_under_humidity_control);
  RUN_TEST(test_fraction_of_humidity_is_dropped);
  RUN_TEST(test_a_wiring_alarm_keeps_temperature_control_off);
  RUN_TEST(test_the_temperature_control_comes_back_when_the_blocking_alarm_ends);
  RUN_TEST(test_a_blocking_alarm_holds_a_running_temperature_control_off);
  RUN_TEST(test_the_review_of_the_block_only_brings_back_what_was_ordered);
  RUN_TEST(test_the_review_of_the_block_switches_nothing_on_after_a_cold_start);
  RUN_TEST(test_an_order_whose_write_failed_is_stored_later);
  RUN_TEST(test_a_cold_start_with_a_therapy_stored_is_an_interrupted_therapy);
  RUN_TEST(test_the_stored_order_is_dropped_when_the_notice_is_over);
  RUN_TEST(test_the_order_of_this_session_stays_when_the_notice_is_over);
  RUN_TEST(test_phototherapy_order_and_language);
  RUN_TEST(test_cold_start_echo_carries_the_stored_mode);
  RUN_TEST(test_cold_start_set_points_switch_nothing_on);
  RUN_TEST(test_resume_command_after_a_reset_that_restores);
  RUN_TEST(test_first_command_already_on_after_a_cold_start_opens_the_window);
  RUN_TEST(test_state_line);
  RUN_TEST(test_service_hours);
  RUN_TEST(test_net_line);
  return UNITY_END();
}
