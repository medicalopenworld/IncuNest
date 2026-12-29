// The baby assistant of the display, the baby in charge and the minutes of
// therapy (baby_session.h).
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <unity.h>
#include <vector>

#include "baby_session.h"
#include "fake_baby_fs.h"
#include "fake_kv_store.h"
#include "nte_table.h"

namespace {

uint32_t g_now = 0;
uint32_t now(void)
{
  return g_now;
}
std::vector<std::string> g_sent;
void send(const char *line)
{
  g_sent.emplace_back(line);
}

constexpr uint32_t kEpoch0 = 1796000000u;
constexpr uint32_t kDay    = 86400u;
constexpr uint32_t kMin    = 60000u;

struct Rig {
  FakeKvStore kv;
  FakeBabyFs fs;
  std::unique_ptr<BabyStore> store;
  std::unique_ptr<BabySession> session;

  Rig() { restart(false); }
  // A start-up of the board on what is stored.
  void restart(bool therapy_resumed)
  {
    store = std::make_unique<BabyStore>(kv, fs, now);
    store->init();
    session = std::make_unique<BabySession>(*store, send);
    session->begin(therapy_resumed);
  }
  BabyStore &st() { return *store; }
  BabySession &se() { return *session; }
  BabyLineResult line(const char *l) { return session->handleLine(l); }
};

std::string rangeLine(uint32_t seq, bool ageKnown, uint16_t ageDays, const NteRange &r)
{
  char buf[96];
  TEST_ASSERT_GREATER_THAN(0, baby_proto_build_range(buf, sizeof(buf), seq, ageKnown, ageDays, &r));
  return buf;
}

} // namespace

void setUp(void)
{
  g_now = kEpoch0;
  g_sent.clear();
}
void tearDown(void) {}

// --- the messages of the assistant ----------------------------------------------

void test_the_list_of_an_empty_unit(void)
{
  Rig r;
  const BabyLineResult res = r.line("HMI,PROFILE_LIST_REQ");
  TEST_ASSERT_EQUAL(BABY_MSG_LIST_REQ, res.type);
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_TRUE(res.answered);
  TEST_ASSERT_EQUAL_size_t(1, g_sent.size());
  TEST_ASSERT_EQUAL_STRING("CTRL,PROFILE_LIST,0\n", g_sent[0].c_str());
}

void test_a_new_baby_through_the_assistant(void)
{
  Rig r;
  BabyLineResult res = r.line("HMI,PROFILE_NEW,Lucia,32");
  TEST_ASSERT_EQUAL(BABY_MSG_NEW, res.type);
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_EQUAL_UINT32(1, res.seq);
  TEST_ASSERT_EQUAL_STRING("CTRL,PROFILE_ACK,1\n", g_sent.back().c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.se().wizardSeq());

  // The sex: stored, no answer.
  g_sent.clear();
  res = r.line("HMI,PROFILE_SEX,1,2");
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_FALSE(res.answered);
  TEST_ASSERT_EQUAL_size_t(0, g_sent.size());
  TEST_ASSERT_EQUAL_UINT8(BABY_SEX_FEMALE, r.st().findBySeq(1)->sex);

  // The weight: stored, and the range for a baby admitted today.
  res = r.line("HMI,PROFILE_WEIGHT,1,1450");
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_EQUAL_UINT16(1450, r.st().findBySeq(1)->weightGrams);
  TEST_ASSERT_EQUAL_UINT16(1450, r.se().wizardGrams());
  TEST_ASSERT_EQUAL_size_t(1, g_sent.size());
  TEST_ASSERT_EQUAL_STRING(rangeLine(1, true, 0, calculateNteRange(1450, 32, 0)).c_str(),
                           g_sent[0].c_str());

  // The list now has it.
  g_sent.clear();
  r.line("HMI,PROFILE_LIST_REQ");
  BabyProfile slots[BABY_ACTIVE_SLOTS];
  r.st().getSlots(slots);
  char expected[256];
  TEST_ASSERT_GREATER_THAN(0, baby_proto_build_list(expected, sizeof(expected), slots));
  TEST_ASSERT_EQUAL_STRING(expected, g_sent[0].c_str());
  TEST_ASSERT_NOT_NULL(strstr(expected, "CTRL,PROFILE_LIST,1,1,Lucia,32,1450"));
}

void test_the_range_follows_the_age(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Dias,30");
  g_now = kEpoch0 + 6 * kDay;
  g_sent.clear();
  r.line("HMI,PROFILE_WEIGHT,1,1200");
  TEST_ASSERT_EQUAL_STRING(rangeLine(1, true, 6, calculateNteRange(1200, 30, 6)).c_str(),
                           g_sent[0].c_str());
}

void test_without_a_clock_the_age_is_asked_for(void)
{
  Rig r;
  g_now = 0;
  r.line("HMI,PROFILE_NEW,Sin hora,30");
  g_sent.clear();
  BabyLineResult res = r.line("HMI,PROFILE_WEIGHT,1,1200");
  TEST_ASSERT_TRUE(res.ok);
  // Age unknown: no range is proposed, and the display asks the operator.
  const NteRange none = {-1.0f, -1.0f, -1.0f, true};
  TEST_ASSERT_EQUAL_STRING(rangeLine(1, false, 0, none).c_str(), g_sent[0].c_str());

  g_sent.clear();
  res = r.line("HMI,PROFILE_AGE_MANUAL,1,9");
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_EQUAL_STRING(rangeLine(1, true, 9, calculateNteRange(1200, 30, 9)).c_str(),
                           g_sent[0].c_str());

  // An age for a baby that is not the one of the assistant: nothing.
  g_sent.clear();
  res = r.line("HMI,PROFILE_AGE_MANUAL,7,9");
  TEST_ASSERT_FALSE(res.ok);
  TEST_ASSERT_EQUAL_size_t(0, g_sent.size());
}

void test_a_skipped_weight_proposes_no_range(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Skip,30");
  g_sent.clear();
  const BabyLineResult res = r.line("HMI,PROFILE_WEIGHT,1,SKIP");
  TEST_ASSERT_TRUE(res.ok);
  const NteRange none = {-1.0f, -1.0f, -1.0f, true};
  TEST_ASSERT_EQUAL_STRING(rangeLine(1, true, 0, none).c_str(), g_sent[0].c_str());
  TEST_ASSERT_EQUAL_UINT16(0, r.st().findBySeq(1)->weightGrams);
  TEST_ASSERT_FALSE(r.fs.has("/weight_active/1.bin"));
}

void test_choosing_a_baby_that_is_there_or_not(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Uno,30");
  r.line("HMI,PROFILE_NEW,Dos,31");
  g_sent.clear();
  BabyLineResult res = r.line("HMI,PROFILE_SELECT,1");
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_EQUAL_STRING("CTRL,PROFILE_ACK,1\n", g_sent.back().c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.se().wizardSeq());

  res = r.line("HMI,PROFILE_SELECT,9");
  TEST_ASSERT_FALSE(res.ok);
  TEST_ASSERT_EQUAL_STRING("CTRL,PROFILE_ACK,0\n", g_sent.back().c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.se().wizardSeq()); // unchanged

  // A weight for an unknown baby: nothing stored, no answer.
  g_sent.clear();
  res = r.line("HMI,PROFILE_WEIGHT,9,1500");
  TEST_ASSERT_FALSE(res.ok);
  TEST_ASSERT_EQUAL_size_t(0, g_sent.size());
}

void test_discharge_kangaroo_and_the_history(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Sale,30");
  r.line("HMI,PROFILE_WEIGHT,1,1500");
  g_sent.clear();

  BabyLineResult res = r.line("HMI,PROFILE_KANGAROO,1");
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_FALSE(res.discharged);
  TEST_ASSERT_EQUAL_STRING("CTRL,PROFILE_ACK,1\n", g_sent.back().c_str());
  TEST_ASSERT_EQUAL_UINT16(1, r.st().findBySeq(1)->kangarooCount);
  res = r.line("HMI,PROFILE_KANGAROO,5");
  TEST_ASSERT_EQUAL_STRING("CTRL,PROFILE_ACK,0\n", g_sent.back().c_str());

  g_now = kEpoch0 + 3 * kDay;
  res   = r.line("HMI,PROFILE_DISCHARGE,1,2,3");
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_TRUE(res.discharged);
  TEST_ASSERT_EQUAL_STRING("CTRL,PROFILE_ACK,1\n", g_sent.back().c_str());
  TEST_ASSERT_NULL(r.st().findBySeq(1));
  res = r.line("HMI,PROFILE_DISCHARGE,1,2,3"); // twice: it is no longer there
  TEST_ASSERT_FALSE(res.ok);
  TEST_ASSERT_FALSE(res.discharged);
  TEST_ASSERT_EQUAL_STRING("CTRL,PROFILE_ACK,0\n", g_sent.back().c_str());

  // The history, as the builder of the protocol writes it.
  g_sent.clear();
  res = r.line("HMI,PROFILE_HISTORY_REQ,0");
  TEST_ASSERT_TRUE(res.ok);
  BabyProfile page[10];
  uint32_t total = 0;
  const uint32_t n = r.st().readHistoryPage(0, 10, page, &total);
  TEST_ASSERT_EQUAL_UINT32(1, n);
  char expected[256];
  TEST_ASSERT_GREATER_THAN(0, baby_proto_build_history(expected, sizeof(expected), 0, total, page, n));
  TEST_ASSERT_EQUAL_STRING(expected, g_sent[0].c_str());
  TEST_ASSERT_NOT_NULL(strstr(expected, "Sale"));

  // And its weight curve, from the archive.
  g_sent.clear();
  res = r.line("HMI,WEIGHT_HISTORY_REQ,1");
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_EQUAL_STRING("CTRL,WEIGHT_HISTORY,1,1,0,1500\n", g_sent[0].c_str());
  // A baby with no curve: an empty answer, not silence.
  g_sent.clear();
  r.line("HMI,WEIGHT_HISTORY_REQ,44");
  TEST_ASSERT_EQUAL_STRING("CTRL,WEIGHT_HISTORY,44,0\n", g_sent[0].c_str());
}

void test_a_malformed_line_does_nothing(void)
{
  Rig r;
  const char *bad[] = {
      "HMI,PROFILE_NEW,,30",        // no name
      "HMI,PROFILE_NEW,Nombre",     // no weeks
      "HMI,PROFILE_WEIGHT,1,12x",   // not a number
      "HMI,PROFILE_DISCHARGE,1,9,0", // not an outcome
      "HMI,PROFILE_SELECT",
      "HMI,PROFILE_UNKNOWN,1",
      "CTRL,PROFILE_LIST,0",
  };
  for (const char *l : bad) {
    const BabyLineResult res = r.line(l);
    TEST_ASSERT_EQUAL_MESSAGE(BABY_MSG_NONE, res.type, l);
    TEST_ASSERT_FALSE(res.answered);
  }
  TEST_ASSERT_EQUAL_size_t(0, g_sent.size());
  TEST_ASSERT_EQUAL(0, r.kv.writes);
  TEST_ASSERT_EQUAL_UINT32(1, r.st().nextSeq());
}

void test_a_full_page_of_the_history_fits_in_the_answer(void)
{
  Rig r;
  // Ten babies with every field at its widest.
  for (int i = 0; i < 10; i++) {
    const uint32_t seq = r.st().createProfile("WWWWWWWWWWWWWWWWWWWWWWW", 255);
    r.st().recordWeight(seq, 65535);
    r.st().discharge(seq, BABY_OUTCOME_TRANSFERRED, BABY_CAUSE_OTHER);
  }
  // Seqs of ten digits, as after a very long life of the unit.
  r.kv.putU32("mb_baby", "nextSeq", 4000000000u);
  r.restart(false);
  g_now = 0xFFFFFFF0u;
  for (int i = 0; i < 10; i++) {
    const uint32_t seq = r.st().createProfile("WWWWWWWWWWWWWWWWWWWWWWW", 255);
    r.st().recordWeight(seq, 65535);
    r.st().discharge(seq, BABY_OUTCOME_TRANSFERRED, BABY_CAUSE_OTHER);
  }
  g_sent.clear();
  const BabyLineResult res = r.line("HMI,PROFILE_HISTORY_REQ,0");
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_EQUAL_size_t(1, g_sent.size());
  TEST_ASSERT_LESS_THAN_size_t(kBabyResponseMax, g_sent[0].size());
  TEST_ASSERT_EQUAL_CHAR('\n', g_sent[0].back());
  TEST_ASSERT_NOT_NULL(strstr(g_sent[0].c_str(), "4000000009"));
}

// --- the baby in charge -----------------------------------------------------------

void test_the_baby_of_the_assistant_takes_charge_when_a_therapy_starts(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Activo,30");
  r.se().onCommand(false);
  TEST_ASSERT_EQUAL_UINT32(0, r.st().activeSeq());
  r.se().onCommand(true); // a therapy goes on
  TEST_ASSERT_EQUAL_UINT32(1, r.st().activeSeq());
  TEST_ASSERT_EQUAL_UINT32(1, r.kv.valueOf<uint32_t>("mb_baby", "activeSeq"));
  const int writes = r.kv.writes;
  r.se().onCommand(true); // the same order every second: nothing is written
  TEST_ASSERT_EQUAL(writes, r.kv.writes);
  r.se().onCommand(false); // the last therapy goes off
  TEST_ASSERT_EQUAL_UINT32(0, r.st().activeSeq());
}

void test_no_assistant_no_baby_in_charge(void)
{
  Rig r;
  r.se().onCommand(true); // the operator skipped the assistant
  TEST_ASSERT_EQUAL_UINT32(0, r.st().activeSeq());
  TEST_ASSERT_EQUAL(0, r.kv.writes);
}

void test_another_baby_chosen_while_a_therapy_runs_does_not_take_charge(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Uno,30");
  r.se().onCommand(true);
  r.line("HMI,PROFILE_NEW,Dos,30");
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(1, r.st().activeSeq()); // as the current firmware
}

// Stage D5 of the display: its SKIP tells the board that nobody was chosen
// (the current firmware has no way to say it and credits the next therapy to
// the baby of an earlier assistant).
void test_the_assistant_can_choose_nobody(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Antes,30");
  r.se().onCommand(true);
  r.se().onCommand(false);
  g_sent.clear();
  const BabyLineResult res = r.line("HMI,PROFILE_SELECT,0");
  TEST_ASSERT_TRUE(res.ok);
  TEST_ASSERT_EQUAL_size_t(1, g_sent.size());
  TEST_ASSERT_EQUAL_STRING("CTRL,PROFILE_ACK,0\n", g_sent[0].c_str());
  TEST_ASSERT_EQUAL_UINT32(0, r.se().wizardSeq());
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(0, r.st().activeSeq());
}

// A choice is used once: without a new one the next start is for nobody.
void test_the_choice_of_the_assistant_is_used_once(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Una vez,30");
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(1, r.st().activeSeq());
  r.se().onCommand(false);
  r.se().onCommand(true); // no assistant in between
  TEST_ASSERT_EQUAL_UINT32(0, r.st().activeSeq());
}

void test_a_choice_never_applied_is_forgotten_when_everything_stops(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Uno,30");
  r.se().onCommand(true);
  r.line("HMI,PROFILE_NEW,Dos,30"); // registered while Uno is treated
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(1, r.st().activeSeq());
  r.se().onCommand(false);
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(0, r.st().activeSeq()); // not Dos
}

// A therapy runs for nobody and a baby is identified when another is added:
// it takes charge with that command, and the therapy already running counts
// for it from then on.
void test_a_baby_chosen_while_a_therapy_runs_for_nobody_takes_charge(void)
{
  Rig r;
  r.se().onCommand(true); // humidity on, assistant skipped
  uint32_t t = 0;
  r.se().account(false, false, true, t);
  t += 5 * kMin;
  r.se().account(false, false, true, t);
  r.line("HMI,PROFILE_NEW,Luego,30");
  TEST_ASSERT_EQUAL_UINT32(0, r.st().activeSeq()); // not before a command
  r.se().onCommand(true); // the temperature goes on as well
  TEST_ASSERT_EQUAL_UINT32(1, r.st().activeSeq());
  r.se().account(false, true, true, t);
  t += 7 * kMin;
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(7, r.st().findBySeq(1)->humidityMinutes); // not the first 5
  TEST_ASSERT_EQUAL_UINT32(7, r.st().findBySeq(1)->thermoMinutes);
  TEST_ASSERT_EQUAL_UINT32(0, r.se().minutesLost());
}

// The board restarts with a therapy running (a reset that restores it). The
// baby in charge is kept; the choice of the assistant, which lived in memory,
// is not. As the current firmware does: see the note on it in the README.
void test_the_baby_in_charge_after_a_restart_of_the_board(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Sigue,30");
  r.se().onCommand(true);
  r.restart(true);
  TEST_ASSERT_EQUAL_UINT32(1, r.st().activeSeq());
  TEST_ASSERT_EQUAL_UINT32(0, r.se().wizardSeq());
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(1, r.st().activeSeq()); // the therapy goes on: kept
  // Therapy off and on again without going through the assistant: nobody is
  // in charge until the display chooses a baby again.
  r.se().onCommand(false);
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(0, r.st().activeSeq());
  r.se().onCommand(false);
  r.line("HMI,PROFILE_SELECT,1");
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(1, r.st().activeSeq());
}

// --- minutes of therapy ------------------------------------------------------------

void test_minutes_go_to_the_baby_in_charge_when_the_therapy_stops(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Min,30");
  r.se().onCommand(true);
  uint32_t t = 5000;
  r.se().account(false, true, false, t);
  const int writes = r.kv.writes;
  t += 9 * kMin + 30000; // 9.5 min of temperature control
  r.se().account(false, true, false, t);
  TEST_ASSERT_EQUAL(writes, r.kv.writes); // nothing written while it runs
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(9, r.st().findBySeq(1)->thermoMinutes);
  TEST_ASSERT_EQUAL_UINT32(0, r.st().findBySeq(1)->phototherapyMinutes);
  TEST_ASSERT_EQUAL_UINT32(0, r.st().findBySeq(1)->humidityMinutes);
  TEST_ASSERT_EQUAL_UINT32(9, r.se().minutesCredited());
}

void test_a_long_therapy_is_written_every_ten_minutes_and_keeps_the_rest(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Largo,30");
  r.se().onCommand(true);
  uint32_t t = 1000;
  r.se().account(true, false, true, t);
  t += 10 * kMin + 45000; // 10 min 45 s
  r.se().account(true, false, true, t);
  TEST_ASSERT_EQUAL_UINT32(10, r.st().findBySeq(1)->phototherapyMinutes);
  TEST_ASSERT_EQUAL_UINT32(10, r.st().findBySeq(1)->humidityMinutes);
  t += 20000; // 11 min 5 s in all
  r.se().account(false, false, true, t); // the lamp goes off
  TEST_ASSERT_EQUAL_UINT32(11, r.st().findBySeq(1)->phototherapyMinutes); // the 45 s were kept
  TEST_ASSERT_EQUAL_UINT32(10, r.st().findBySeq(1)->humidityMinutes);
}

void test_short_stretches_under_a_minute_credit_nothing(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Corto,30");
  r.se().onCommand(true);
  uint32_t t = 0;
  for (int i = 0; i < 5; i++) {
    r.se().account(true, false, false, t);
    t += 50000;
    r.se().account(false, false, false, t);
    t += 1000;
  }
  TEST_ASSERT_EQUAL_UINT32(0, r.st().findBySeq(1)->phototherapyMinutes); // as the current firmware
}

void test_nobody_in_charge_nothing_credited(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Nadie,30");
  // No therapy edge seen by onCommand: nobody is in charge.
  r.se().account(true, true, true, 0);
  r.se().account(false, false, false, 30 * kMin);
  TEST_ASSERT_EQUAL_UINT32(0, r.st().findBySeq(1)->thermoMinutes);
  TEST_ASSERT_EQUAL_UINT32(0, r.se().minutesCredited());
  TEST_ASSERT_EQUAL_UINT32(0, r.se().minutesLost());
}

void test_minutes_of_a_baby_that_left_are_counted_as_lost(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Se va,30");
  r.se().onCommand(true);
  r.se().account(false, true, false, 0);
  r.line("HMI,PROFILE_DISCHARGE,1,1,0"); // discharged with the control still on
  r.se().account(false, false, false, 7 * kMin);
  TEST_ASSERT_EQUAL_UINT32(7, r.se().minutesLost());
  TEST_ASSERT_EQUAL_UINT32(0, r.se().minutesCredited());
}

void test_the_minutes_survive_the_wrap_of_the_clock(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Vuelta,30");
  r.se().onCommand(true);
  uint32_t t = 0xFFFFFFFFu - 2 * kMin; // two minutes before the 32-bit clock wraps
  r.se().account(false, true, false, t);
  t += 5 * kMin; // wraps
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(5, r.st().findBySeq(1)->thermoMinutes);
}

void test_the_minutes_go_on_after_a_restart_with_the_therapy_running(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Reinicio,30");
  r.se().onCommand(true);
  r.se().account(false, true, false, 0);
  r.restart(true); // what was not written yet is lost, as today
  r.se().account(false, true, false, 1000);
  r.se().account(false, false, false, 1000 + 3 * kMin);
  TEST_ASSERT_EQUAL_UINT32(3, r.st().findBySeq(1)->thermoMinutes);
}

void test_after_a_wipe_the_session_forgets_its_babies(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Borrado,30");
  r.se().onCommand(true);
  r.se().account(false, true, false, 0);
  r.st().wipeAll();
  r.se().forget();
  TEST_ASSERT_EQUAL_UINT32(0, r.se().wizardSeq());
  // The control that was running stops: nothing to credit, nothing lost.
  r.se().account(false, false, false, 20 * kMin);
  TEST_ASSERT_EQUAL_UINT32(0, r.se().minutesLost());
  // A therapy off and on does not put a baby that is gone in charge.
  r.se().onCommand(false);
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(0, r.st().activeSeq());
}

// Finding PRB-82: the baby of the assistant, discharged before any therapy
// started, does not take charge of the next one.
void test_a_discharged_baby_of_the_assistant_never_takes_charge(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Uno,30");
  r.line("HMI,PROFILE_WEIGHT,1,1500"); // the assistant goes on: the choice waits
  TEST_ASSERT_EQUAL_UINT32(1, r.se().wizardSeq());
  TEST_ASSERT_TRUE(r.line("HMI,PROFILE_DISCHARGE,1,2,3").discharged);
  TEST_ASSERT_EQUAL_UINT32(0, r.se().wizardSeq());
  TEST_ASSERT_EQUAL_UINT16(0, r.se().wizardGrams());
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(0, r.st().activeSeq());
  uint32_t t = 5000;
  r.se().account(false, true, false, t);
  t += 5 * kMin;
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(0, r.se().minutesLost()); // nobody to credit, nothing lost
  r.se().onCommand(false);

  // The discharge of another baby leaves the assistant alone.
  r.line("HMI,PROFILE_NEW,Dos,30");
  r.line("HMI,PROFILE_NEW,Tres,30");
  TEST_ASSERT_EQUAL_UINT32(3, r.se().wizardSeq());
  TEST_ASSERT_TRUE(r.line("HMI,PROFILE_DISCHARGE,2,2,3").discharged);
  TEST_ASSERT_EQUAL_UINT32(3, r.se().wizardSeq());
  r.se().onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(3, r.st().activeSeq());
}

// --- the temperature control off with a registered baby ---------------------------

// A baby with the temperature control on, at t.
uint32_t controlOnForANewBaby(Rig &r, const char *name)
{
  char line[64];
  snprintf(line, sizeof(line), "HMI,PROFILE_NEW,%s,30", name);
  r.line(line);
  r.se().onCommand(true);
  uint32_t t = 5000;
  r.se().account(false, true, false, t);
  t += 20 * kMin;
  r.se().account(false, true, false, t);
  TEST_ASSERT_EQUAL_UINT32(0, r.se().controlOffSeq()); // on: nothing to watch
  TEST_ASSERT_FALSE(r.se().controlOffDue());
  return t;
}

void test_control_off_with_a_baby_is_told_after_fifteen_minutes(void)
{
  Rig r;
  uint32_t t = controlOnForANewBaby(r, "Ctl");
  r.se().onCommand(false); // everything off: nobody is in charge any more
  t += 1000;
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(1, r.se().controlOffSeq());
  TEST_ASSERT_FALSE(r.se().controlOffDue());

  t += kBabyControlOffDelayMs - 1000;
  r.se().account(false, false, false, t);
  TEST_ASSERT_FALSE(r.se().controlOffDue());
  t += 1000;
  r.se().account(false, false, false, t);
  TEST_ASSERT_TRUE(r.se().controlOffDue());
  // It stays, an hour later too.
  t += 60 * kMin;
  r.se().account(false, false, false, t);
  TEST_ASSERT_TRUE(r.se().controlOffDue());
  TEST_ASSERT_EQUAL_UINT32(1, r.se().controlOffSeq());

  // The control goes on again, for nobody this time: over.
  r.se().onCommand(true);
  r.se().account(false, true, false, t + 1000);
  TEST_ASSERT_FALSE(r.se().controlOffDue());
  TEST_ASSERT_EQUAL_UINT32(0, r.se().controlOffSeq());
  // And off again: it ran for nobody, nothing to watch.
  r.se().onCommand(false);
  r.se().account(false, false, false, t + 2000);
  r.se().account(false, false, false, t + 2000 + 2 * kBabyControlOffDelayMs);
  TEST_ASSERT_FALSE(r.se().controlOffDue());
}

void test_control_off_for_nobody_is_not_told(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Otro,30");
  r.line("HMI,PROFILE_SELECT,0"); // the assistant chose nobody
  r.se().onCommand(true);
  uint32_t t = 5000;
  r.se().account(false, true, false, t);
  r.se().onCommand(false);
  t += 1000;
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(0, r.se().controlOffSeq());
  t += 2 * kBabyControlOffDelayMs;
  r.se().account(false, false, false, t);
  TEST_ASSERT_FALSE(r.se().controlOffDue());
}

// A baby that only had the phototherapy never had the control on.
void test_a_baby_that_never_had_the_control_on_is_not_told(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Foto,30");
  r.se().onCommand(true);
  uint32_t t = 5000;
  r.se().account(true, false, false, t);
  t += 30 * kMin;
  r.se().account(true, false, false, t);
  r.se().onCommand(false);
  r.se().account(false, false, false, t + 1000);
  r.se().account(false, false, false, t + 1000 + 2 * kBabyControlOffDelayMs);
  TEST_ASSERT_EQUAL_UINT32(0, r.se().controlOffSeq());
  TEST_ASSERT_FALSE(r.se().controlOffDue());
}

void test_a_baby_out_with_the_mother_is_not_told(void)
{
  Rig r;
  uint32_t t = controlOnForANewBaby(r, "Mama");
  r.se().onCommand(false);
  t += 1000;
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(1, r.se().controlOffSeq());
  TEST_ASSERT_TRUE(r.line("HMI,PROFILE_KANGAROO,1").ok);
  TEST_ASSERT_EQUAL_UINT32(0, r.se().controlOffSeq());
  t += 2 * kBabyControlOffDelayMs;
  r.se().account(false, false, false, t);
  TEST_ASSERT_FALSE(r.se().controlOffDue());

  // Back in, the control on and off again: there is no end of the outing, so
  // the watch starts anew.
  r.line("HMI,PROFILE_SELECT,1");
  r.se().onCommand(true);
  t += 1000;
  r.se().account(false, true, false, t);
  r.se().onCommand(false);
  t += 1000;
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(1, r.se().controlOffSeq());
  // Told already: noting the outing takes it away.
  t += kBabyControlOffDelayMs;
  r.se().account(false, false, false, t);
  TEST_ASSERT_TRUE(r.se().controlOffDue());
  TEST_ASSERT_TRUE(r.line("HMI,PROFILE_KANGAROO,1").ok);
  TEST_ASSERT_FALSE(r.se().controlOffDue());
}

// The outing noted before the account() that sees the control off.
void test_an_outing_noted_at_once_starts_no_watch(void)
{
  Rig r;
  uint32_t t = controlOnForANewBaby(r, "Ya");
  r.se().onCommand(false);
  TEST_ASSERT_TRUE(r.line("HMI,PROFILE_KANGAROO,1").ok);
  t += 1000;
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(0, r.se().controlOffSeq());
  t += 2 * kBabyControlOffDelayMs;
  r.se().account(false, false, false, t);
  TEST_ASSERT_FALSE(r.se().controlOffDue());
}

// An outing noted while the control keeps running explains nothing later.
void test_an_outing_noted_while_the_control_runs_does_not_count(void)
{
  Rig r;
  uint32_t t = controlOnForANewBaby(r, "Antes");
  TEST_ASSERT_TRUE(r.line("HMI,PROFILE_KANGAROO,1").ok);
  t += 5 * kMin;
  r.se().account(false, true, false, t); // still on
  r.se().onCommand(false);
  t += 1000;
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(1, r.se().controlOffSeq());
  t += kBabyControlOffDelayMs;
  r.se().account(false, false, false, t);
  TEST_ASSERT_TRUE(r.se().controlOffDue());
}

void test_a_discharged_baby_is_not_told(void)
{
  Rig r;
  uint32_t t = controlOnForANewBaby(r, "Alta");
  r.se().onCommand(false);
  t += 1000;
  r.se().account(false, false, false, t);
  t += kBabyControlOffDelayMs;
  r.se().account(false, false, false, t);
  TEST_ASSERT_TRUE(r.se().controlOffDue());
  TEST_ASSERT_TRUE(r.line("HMI,PROFILE_DISCHARGE,1,2,3").discharged);
  TEST_ASSERT_FALSE(r.se().controlOffDue());
  TEST_ASSERT_EQUAL_UINT32(0, r.se().controlOffSeq());
  r.se().account(false, false, false, t + kBabyControlOffDelayMs);
  TEST_ASSERT_FALSE(r.se().controlOffDue());
}

// The baby stays under the lamp with the heat off: it is in the unit.
void test_the_phototherapy_running_does_not_hide_the_control_off(void)
{
  Rig r;
  uint32_t t = controlOnForANewBaby(r, "Luz");
  r.se().onCommand(true); // the temperature goes off, the phototherapy stays
  t += 1000;
  r.se().account(true, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(1, r.st().activeSeq()); // still in charge
  TEST_ASSERT_EQUAL_UINT32(1, r.se().controlOffSeq());
  t += kBabyControlOffDelayMs;
  r.se().account(true, false, false, t);
  TEST_ASSERT_TRUE(r.se().controlOffDue());
}

void test_the_watch_survives_the_wrap_of_the_clock_and_a_wipe_ends_it(void)
{
  Rig r;
  r.line("HMI,PROFILE_NEW,Vuelta,30");
  r.se().onCommand(true);
  uint32_t t = 0xFFFFFFFFu - 5 * kMin;
  r.se().account(false, true, false, t - 1000);
  r.se().onCommand(false);
  r.se().account(false, false, false, t);
  TEST_ASSERT_EQUAL_UINT32(1, r.se().controlOffSeq());
  t += kBabyControlOffDelayMs - 1000; // past the wrap
  r.se().account(false, false, false, t);
  TEST_ASSERT_FALSE(r.se().controlOffDue());
  t += 1000;
  r.se().account(false, false, false, t);
  TEST_ASSERT_TRUE(r.se().controlOffDue());

  r.st().wipeAll();
  r.se().forget();
  TEST_ASSERT_FALSE(r.se().controlOffDue());
  TEST_ASSERT_EQUAL_UINT32(0, r.se().controlOffSeq());
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_list_of_an_empty_unit);
  RUN_TEST(test_a_new_baby_through_the_assistant);
  RUN_TEST(test_the_range_follows_the_age);
  RUN_TEST(test_without_a_clock_the_age_is_asked_for);
  RUN_TEST(test_a_skipped_weight_proposes_no_range);
  RUN_TEST(test_choosing_a_baby_that_is_there_or_not);
  RUN_TEST(test_discharge_kangaroo_and_the_history);
  RUN_TEST(test_a_malformed_line_does_nothing);
  RUN_TEST(test_a_full_page_of_the_history_fits_in_the_answer);
  RUN_TEST(test_the_baby_of_the_assistant_takes_charge_when_a_therapy_starts);
  RUN_TEST(test_no_assistant_no_baby_in_charge);
  RUN_TEST(test_another_baby_chosen_while_a_therapy_runs_does_not_take_charge);
  RUN_TEST(test_the_assistant_can_choose_nobody);
  RUN_TEST(test_the_choice_of_the_assistant_is_used_once);
  RUN_TEST(test_a_choice_never_applied_is_forgotten_when_everything_stops);
  RUN_TEST(test_a_baby_chosen_while_a_therapy_runs_for_nobody_takes_charge);
  RUN_TEST(test_the_baby_in_charge_after_a_restart_of_the_board);
  RUN_TEST(test_minutes_go_to_the_baby_in_charge_when_the_therapy_stops);
  RUN_TEST(test_a_long_therapy_is_written_every_ten_minutes_and_keeps_the_rest);
  RUN_TEST(test_short_stretches_under_a_minute_credit_nothing);
  RUN_TEST(test_nobody_in_charge_nothing_credited);
  RUN_TEST(test_minutes_of_a_baby_that_left_are_counted_as_lost);
  RUN_TEST(test_the_minutes_survive_the_wrap_of_the_clock);
  RUN_TEST(test_the_minutes_go_on_after_a_restart_with_the_therapy_running);
  RUN_TEST(test_after_a_wipe_the_session_forgets_its_babies);
  RUN_TEST(test_a_discharged_baby_of_the_assistant_never_takes_charge);
  RUN_TEST(test_control_off_with_a_baby_is_told_after_fifteen_minutes);
  RUN_TEST(test_control_off_for_nobody_is_not_told);
  RUN_TEST(test_a_baby_that_never_had_the_control_on_is_not_told);
  RUN_TEST(test_a_baby_out_with_the_mother_is_not_told);
  RUN_TEST(test_an_outing_noted_at_once_starts_no_watch);
  RUN_TEST(test_an_outing_noted_while_the_control_runs_does_not_count);
  RUN_TEST(test_a_discharged_baby_is_not_told);
  RUN_TEST(test_the_phototherapy_running_does_not_hide_the_control_off);
  RUN_TEST(test_the_watch_survives_the_wrap_of_the_clock_and_a_wipe_ends_it);
  return UNITY_END();
}
