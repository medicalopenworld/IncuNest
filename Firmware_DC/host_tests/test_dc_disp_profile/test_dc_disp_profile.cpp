// Stage D4: the baby profiles on the display (disp_profile). The replies are
// written by the board's own builders (baby_profile_protocol) and the orders
// read back by the board's own parser, so that both ends are known to match.
#include <cstring>

#include <unity.h>

#include "modules/baby_profile/baby_profile_protocol.h"
#include "disp_profile.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

BabyProfile profile(uint32_t seq, const char *name, uint8_t gest, uint16_t w)
{
  BabyProfile p{};
  p.slotUsed = true;
  p.seq      = seq;
  strncpy(p.name, name, sizeof(p.name) - 1);
  p.gestWeeks           = gest;
  p.weightGrams         = w;
  p.kangarooCount       = 2;
  p.phototherapyMinutes = 200;
  p.thermoMinutes       = 61;
  p.humidityMinutes     = 0;
  return p;
}

char line[1600];

// The builders end the line with '\n'; the display's reader takes it off.
void chop()
{
  const size_t n = strlen(line);
  if (n > 0 && line[n - 1] == '\n') {
    line[n - 1] = '\0';
  }
}

} // namespace

void test_list_from_the_board(void)
{
  BabyProfile slots[BABY_ACTIVE_SLOTS] = {};
  slots[0] = profile(7, "ANA MARIA", 32, 1650);
  slots[2] = profile(9, "LUIS", 28, 0);
  TEST_ASSERT_GREATER_THAN(0, baby_proto_build_list(line, sizeof(line), slots));
  chop();
  DispProfileList l{};
  TEST_ASSERT_TRUE(dispParseProfileList(line, &l));
  TEST_ASSERT_EQUAL(2, l.n);
  TEST_ASSERT_EQUAL_UINT32(7, l.b[0].seq);
  TEST_ASSERT_EQUAL_STRING("ANA MARIA", l.b[0].name);
  TEST_ASSERT_EQUAL(32, l.b[0].gest_weeks);
  TEST_ASSERT_EQUAL(1650, l.b[0].weight_g);
  TEST_ASSERT_EQUAL(2, l.b[0].kangaroo);
  TEST_ASSERT_EQUAL_UINT32(200, l.b[0].photo_min);
  TEST_ASSERT_EQUAL_UINT32(61, l.b[0].thermo_min);
  TEST_ASSERT_EQUAL_STRING("LUIS", l.b[1].name);
  TEST_ASSERT_EQUAL(0, l.b[1].weight_g);
}

void test_empty_list(void)
{
  BabyProfile slots[BABY_ACTIVE_SLOTS] = {};
  baby_proto_build_list(line, sizeof(line), slots);
  chop();
  DispProfileList l{};
  l.n = 9;
  TEST_ASSERT_TRUE(dispParseProfileList(line, &l));
  TEST_ASSERT_EQUAL(0, l.n);
}

void test_list_refuses_damage(void)
{
  DispProfileList l{};
  // Empty name: strtok_r would have shifted the fields.
  TEST_ASSERT_FALSE(dispParseProfileList("CTRL,PROFILE_LIST,1,7,,32,1650,2,200,61,0", &l));
  // One field short, one too many, four babies, a letter in a number.
  TEST_ASSERT_FALSE(dispParseProfileList("CTRL,PROFILE_LIST,1,7,ANA,32,1650,2,200,61", &l));
  TEST_ASSERT_FALSE(dispParseProfileList("CTRL,PROFILE_LIST,1,7,ANA,32,1650,2,200,61,0,5", &l));
  TEST_ASSERT_FALSE(dispParseProfileList("CTRL,PROFILE_LIST,4", &l));
  TEST_ASSERT_FALSE(dispParseProfileList("CTRL,PROFILE_LIST,1,7,ANA,3x,1650,2,200,61,0", &l));
  // A name longer than the board keeps.
  TEST_ASSERT_FALSE(dispParseProfileList(
      "CTRL,PROFILE_LIST,1,7,ABCDEFGHIJKLMNOPQRSTUVWX,32,1650,2,200,61,0", &l));
  // seq 0 is "no baby".
  TEST_ASSERT_FALSE(dispParseProfileList("CTRL,PROFILE_LIST,1,0,ANA,32,1650,2,200,61,0", &l));
}

void test_ack_and_range(void)
{
  uint32_t seq = 99;
  TEST_ASSERT_TRUE(dispParseProfileAck("CTRL,PROFILE_ACK,12", &seq));
  TEST_ASSERT_EQUAL_UINT32(12, seq);
  TEST_ASSERT_TRUE(dispParseProfileAck("CTRL,PROFILE_ACK,0", &seq));
  TEST_ASSERT_EQUAL_UINT32(0, seq);
  TEST_ASSERT_FALSE(dispParseProfileAck("CTRL,PROFILE_ACK,", &seq));
  TEST_ASSERT_FALSE(dispParseProfileAck("CTRL,PROFILE_ACK,1,2", &seq));

  NteRange r{};
  r.lo  = 32.5f;
  r.hi  = 34.0f;
  r.mid = 33.2f;
  TEST_ASSERT_GREATER_THAN(0, baby_proto_build_range(line, sizeof(line), 12, true, 3, &r));
  chop();
  DispProfileRange dr{};
  TEST_ASSERT_TRUE(dispParseProfileRange(line, &dr));
  TEST_ASSERT_EQUAL_UINT32(12, dr.seq);
  TEST_ASSERT_TRUE(dr.age_known);
  TEST_ASSERT_EQUAL(3, dr.age_days);
  TEST_ASSERT_EQUAL(325, dr.lo_tenths);
  TEST_ASSERT_EQUAL(340, dr.hi_tenths);
  TEST_ASSERT_EQUAL(332, dr.mid_tenths);
  TEST_ASSERT_FALSE(dr.estimated);
  TEST_ASSERT_TRUE(dispRangeUsable(dr));
  TEST_ASSERT_FALSE(dispParseProfileRange("CTRL,PROFILE_RANGE,12,1,3", &dr));

  // No range: the board sends -1.0 and estimated, with or without the age.
  NteRange none = {-1.0f, -1.0f, -1.0f, true};
  TEST_ASSERT_GREATER_THAN(0, baby_proto_build_range(line, sizeof(line), 7, false, 0, &none));
  chop();
  TEST_ASSERT_TRUE(dispParseProfileRange(line, &dr));
  TEST_ASSERT_EQUAL_UINT32(7, dr.seq);
  TEST_ASSERT_FALSE(dr.age_known);
  TEST_ASSERT_EQUAL(-10, dr.mid_tenths);
  TEST_ASSERT_TRUE(dr.estimated);
  TEST_ASSERT_FALSE(dispRangeUsable(dr));

  // A damaged temperature is refused whole, never read in part.
  TEST_ASSERT_FALSE(dispParseProfileRange("CTRL,PROFILE_RANGE,12,1,3,32.5,34,33.2,0", &dr));
  TEST_ASSERT_FALSE(dispParseProfileRange("CTRL,PROFILE_RANGE,12,1,3,32.5,34.0,33.2x,0", &dr));
  TEST_ASSERT_FALSE(dispParseProfileRange("CTRL,PROFILE_RANGE,12,2,3,32.5,34.0,33.2,0", &dr));
}

void test_history_from_the_board(void)
{
  BabyProfile rec[10] = {};
  for (int i = 0; i < 10; i++) {
    // Longest names: the worst line the board can send.
    rec[i]                 = profile(100 + i, "ABCDEFGHIJKLMNOPQRSTUVW", 40, 65535);
    rec[i].admissionEpoch  = 1765800000u;
    rec[i].dischargeEpoch  = 4000000000u;
    rec[i].outcome         = 2;
    rec[i].cause           = 6;
    rec[i].kangarooCount   = 65535;
    rec[i].phototherapyMinutes = 4000000000u;
  }
  const int n = baby_proto_build_history(line, sizeof(line), 3, 34, rec, 10);
  TEST_ASSERT_GREATER_THAN(0, n);
  TEST_ASSERT_LESS_THAN(1280, n); // the board's buffer
  chop();
  DispProfileHistory h{};
  TEST_ASSERT_TRUE(dispParseProfileHistory(line, &h));
  TEST_ASSERT_EQUAL_UINT32(3, h.page);
  TEST_ASSERT_EQUAL_UINT32(34, h.total);
  TEST_ASSERT_EQUAL(10, h.n);
  TEST_ASSERT_EQUAL_UINT32(109, h.b[9].seq);
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNOPQRSTUVW", h.b[9].name);
  TEST_ASSERT_EQUAL_UINT32(1765800000u, h.b[9].admission_epoch);
  TEST_ASSERT_EQUAL_UINT32(4000000000u, h.b[9].discharge_epoch);
  TEST_ASSERT_EQUAL(2, h.b[9].outcome);
  TEST_ASSERT_EQUAL(6, h.b[9].cause);
  TEST_ASSERT_EQUAL_UINT32(4000000000u, h.b[9].photo_min);
}

void test_history_refuses_bad_codes(void)
{
  DispProfileHistory h{};
  TEST_ASSERT_TRUE(
      dispParseProfileHistory("CTRL,PROFILE_HISTORY,0,1,1,5,ANA,32,1650,1,2,3,6,0,0,0,0", &h));
  TEST_ASSERT_FALSE( // outcome 4
      dispParseProfileHistory("CTRL,PROFILE_HISTORY,0,1,1,5,ANA,32,1650,1,2,4,0,0,0,0,0", &h));
  TEST_ASSERT_FALSE( // cause 7
      dispParseProfileHistory("CTRL,PROFILE_HISTORY,0,1,1,5,ANA,32,1650,1,2,2,7,0,0,0,0", &h));
  TEST_ASSERT_FALSE(dispParseProfileHistory("CTRL,PROFILE_HISTORY,0,1,11", &h));
  TEST_ASSERT_TRUE(dispParseProfileHistory("CTRL,PROFILE_HISTORY,0,0,0", &h));
  TEST_ASSERT_EQUAL(0, h.n);
}

void test_weight_history_from_the_board(void)
{
  BabyWeightPoint pts[50];
  for (int i = 0; i < 50; i++) {
    pts[i].dayOffset   = static_cast<uint16_t>(i);
    pts[i].weightGrams = static_cast<uint16_t>(1000 + 10 * i);
  }
  TEST_ASSERT_GREATER_THAN(0, baby_proto_build_weight_history(line, sizeof(line), 7, pts, 50));
  chop();
  DispWeightHistory w{};
  TEST_ASSERT_TRUE(dispParseWeightHistory(line, &w));
  TEST_ASSERT_EQUAL_UINT32(7, w.seq);
  TEST_ASSERT_EQUAL(50, w.n);
  TEST_ASSERT_EQUAL(49, w.p[49].day);
  TEST_ASSERT_EQUAL(1490, w.p[49].grams);
  TEST_ASSERT_FALSE(dispParseWeightHistory("CTRL,WEIGHT_HISTORY,7,51", &w));
  TEST_ASSERT_FALSE(dispParseWeightHistory("CTRL,WEIGHT_HISTORY,7,1,3", &w));
}

void test_orders_read_by_the_board(void)
{
  BabyProtoMsg m{};
  char b[64];
  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileListReq(b, sizeof(b)));
  TEST_ASSERT_EQUAL(BABY_MSG_LIST_REQ, baby_proto_parse(b, &m));

  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileNew(b, sizeof(b), "  ANA MARIA ", 31));
  TEST_ASSERT_EQUAL(BABY_MSG_NEW, baby_proto_parse(b, &m));
  TEST_ASSERT_EQUAL_STRING("ANA MARIA", m.name);
  TEST_ASSERT_EQUAL(31, m.gestWeeks);

  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileSex(b, sizeof(b), 12, kDispSexGirl));
  TEST_ASSERT_EQUAL(BABY_MSG_SEX, baby_proto_parse(b, &m));
  TEST_ASSERT_EQUAL(2, m.sex);

  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileSelect(b, sizeof(b), 12));
  TEST_ASSERT_EQUAL(BABY_MSG_SELECT, baby_proto_parse(b, &m));
  TEST_ASSERT_EQUAL_UINT32(12, m.seq);

  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileWeight(b, sizeof(b), 12, 1650));
  TEST_ASSERT_EQUAL(BABY_MSG_WEIGHT, baby_proto_parse(b, &m));
  TEST_ASSERT_EQUAL(1650, m.grams);
  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileWeight(b, sizeof(b), 12, 0));
  TEST_ASSERT_EQUAL_STRING("HMI,PROFILE_WEIGHT,12,SKIP", b);
  TEST_ASSERT_EQUAL(BABY_MSG_WEIGHT, baby_proto_parse(b, &m));
  TEST_ASSERT_EQUAL(0, m.grams);

  // Nobody (the SKIP of the wizard, stage D5).
  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileSelect(b, sizeof(b), 0));
  TEST_ASSERT_EQUAL(BABY_MSG_SELECT, baby_proto_parse(b, &m));
  TEST_ASSERT_EQUAL_UINT32(0, m.seq);

  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileAgeManual(b, sizeof(b), 12, 9));
  TEST_ASSERT_EQUAL(BABY_MSG_AGE_MANUAL, baby_proto_parse(b, &m));
  TEST_ASSERT_EQUAL_UINT32(12, m.seq);
  TEST_ASSERT_EQUAL(9, m.ageDays);
  TEST_ASSERT_EQUAL(0, dispBuildProfileAgeManual(b, sizeof(b), 12, 366));

  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileKangaroo(b, sizeof(b), 12));
  TEST_ASSERT_EQUAL(BABY_MSG_KANGAROO, baby_proto_parse(b, &m));
  TEST_ASSERT_EQUAL_UINT32(12, m.seq);
  TEST_ASSERT_EQUAL(0, dispBuildProfileKangaroo(b, sizeof(b), 0));

  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileDischarge(b, sizeof(b), 12, 2, 4));
  TEST_ASSERT_EQUAL(BABY_MSG_DISCHARGE, baby_proto_parse(b, &m));
  TEST_ASSERT_EQUAL(2, m.outcome);
  TEST_ASSERT_EQUAL(4, m.cause);
  // A cause only with "deceased", as the current display.
  dispBuildProfileDischarge(b, sizeof(b), 12, 1, 4);
  TEST_ASSERT_EQUAL_STRING("HMI,PROFILE_DISCHARGE,12,1,0", b);

  TEST_ASSERT_GREATER_THAN(0, dispBuildProfileHistoryReq(b, sizeof(b), 2));
  TEST_ASSERT_EQUAL(BABY_MSG_HISTORY_REQ, baby_proto_parse(b, &m));
  TEST_ASSERT_EQUAL_UINT32(2, m.page);

  TEST_ASSERT_GREATER_THAN(0, dispBuildWeightHistoryReq(b, sizeof(b), 12));
  TEST_ASSERT_EQUAL(BABY_MSG_WEIGHT_HISTORY_REQ, baby_proto_parse(b, &m));
}

void test_orders_refuse_what_cannot_be_sent(void)
{
  char b[64];
  TEST_ASSERT_EQUAL(0, dispBuildProfileNew(b, sizeof(b), "ANA,MARIA", 31));
  TEST_ASSERT_EQUAL(0, dispBuildProfileNew(b, sizeof(b), "   ", 31));
  TEST_ASSERT_EQUAL(0, dispBuildProfileSex(b, sizeof(b), 0, 1));
  TEST_ASSERT_EQUAL(0, dispBuildProfileSex(b, sizeof(b), 3, 3));
  TEST_ASSERT_EQUAL(0, dispBuildProfileDischarge(b, sizeof(b), 3, 4, 0));
  TEST_ASSERT_EQUAL(0, dispBuildProfileListReq(b, 5)); // too small
}

void test_typed_name(void)
{
  char n[kDispBabyNameLen];
  TEST_ASSERT_TRUE(dispReadBabyName("  ANA  MARIA ", n, sizeof(n)));
  TEST_ASSERT_EQUAL_STRING("ANA  MARIA", n);
  TEST_ASSERT_FALSE(dispReadBabyName("   ", n, sizeof(n)));
  TEST_ASSERT_FALSE(dispReadBabyName("", n, sizeof(n)));
  TEST_ASSERT_FALSE(dispReadBabyName("ANA,M", n, sizeof(n)));
  TEST_ASSERT_FALSE(dispReadBabyName("Ana", n, sizeof(n)));
  TEST_ASSERT_TRUE(dispReadBabyName("ABCDEFGHIJKLMNOPQRSTUVWXYZ", n, sizeof(n)));
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNOPQRSTUVW", n);
  TEST_ASSERT_TRUE(dispReadBabyName("ABCDEFGHIJKLMNOPQRSTUV X", n, sizeof(n)));
  TEST_ASSERT_EQUAL_STRING("ABCDEFGHIJKLMNOPQRSTUV", n); // no space left at the end
}

void test_typed_number(void)
{
  unsigned v = 0;
  TEST_ASSERT_TRUE(dispReadNumber("32", 20, 40, &v));
  TEST_ASSERT_EQUAL(32, v);
  TEST_ASSERT_FALSE(dispReadNumber("19", 20, 40, &v));
  TEST_ASSERT_FALSE(dispReadNumber("41", 20, 40, &v));
  TEST_ASSERT_FALSE(dispReadNumber("", 20, 40, &v));
  TEST_ASSERT_FALSE(dispReadNumber("3 2", 20, 40, &v));
  TEST_ASSERT_FALSE(dispReadNumber("100000", 0, 200000, &v));
  TEST_ASSERT_TRUE(dispReadNumber("400", kDispWeightGMin, kDispWeightGMax, &v));
  TEST_ASSERT_TRUE(dispReadNumber("5000", kDispWeightGMin, kDispWeightGMax, &v));
}

void test_minutes_and_dates(void)
{
  char s[24];
  dispFmtMinutes(0, s, sizeof(s));
  TEST_ASSERT_EQUAL_STRING("0m", s);
  dispFmtMinutes(45, s, sizeof(s));
  TEST_ASSERT_EQUAL_STRING("45m", s);
  dispFmtMinutes(180, s, sizeof(s));
  TEST_ASSERT_EQUAL_STRING("3h", s);
  dispFmtMinutes(200, s, sizeof(s));
  TEST_ASSERT_EQUAL_STRING("3h 20m", s);
  dispFmtDate(0, 0, s, sizeof(s));
  TEST_ASSERT_EQUAL_STRING("--", s);
  dispFmtDate(1765843200u, 0, s, sizeof(s)); // 2025-12-16 00:00 UTC
  TEST_ASSERT_EQUAL_STRING("2025-12-16", s);
  dispFmtDate(1765843200u, -3600, s, sizeof(s)); // one hour west: the day before
  TEST_ASSERT_EQUAL_STRING("2025-12-15", s);
}

void test_chart_axes(void)
{
  DispWeightHistory h{};
  DispWeightAxes a{};
  TEST_ASSERT_FALSE(dispWeightAxes(h, &a));
  // One point on day 0: by sample, 0..1, two ticks.
  h.n    = 1;
  h.p[0] = {0, 1650};
  TEST_ASSERT_TRUE(dispWeightAxes(h, &a));
  TEST_ASSERT_FALSE(a.by_day);
  TEST_ASSERT_EQUAL(1, a.x_max);
  TEST_ASSERT_EQUAL(2, a.x_ticks);
  TEST_ASSERT_EQUAL(1500, a.y_min);
  TEST_ASSERT_EQUAL(1800, a.y_max);
  // Over 12 days: by day, 5 ticks.
  h.n    = 3;
  h.p[1] = {5, 1580};
  h.p[2] = {12, 1720};
  TEST_ASSERT_TRUE(dispWeightAxes(h, &a));
  TEST_ASSERT_TRUE(a.by_day);
  TEST_ASSERT_EQUAL(12, a.x_max);
  TEST_ASSERT_EQUAL(5, a.x_ticks);
  TEST_ASSERT_EQUAL(1400, a.y_min);
  TEST_ASSERT_EQUAL(1900, a.y_max);
  // Light baby: no negative axis.
  h.n    = 1;
  h.p[0] = {0, 60};
  dispWeightAxes(h, &a);
  TEST_ASSERT_EQUAL(0, a.y_min);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_list_from_the_board);
  RUN_TEST(test_empty_list);
  RUN_TEST(test_list_refuses_damage);
  RUN_TEST(test_ack_and_range);
  RUN_TEST(test_history_from_the_board);
  RUN_TEST(test_history_refuses_bad_codes);
  RUN_TEST(test_weight_history_from_the_board);
  RUN_TEST(test_orders_read_by_the_board);
  RUN_TEST(test_orders_refuse_what_cannot_be_sent);
  RUN_TEST(test_typed_name);
  RUN_TEST(test_typed_number);
  RUN_TEST(test_minutes_and_dates);
  RUN_TEST(test_chart_axes);
  return UNITY_END();
}
