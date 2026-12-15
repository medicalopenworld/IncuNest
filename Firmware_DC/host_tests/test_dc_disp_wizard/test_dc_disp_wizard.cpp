// Stage D5 of the display: the baby wizard, the baby in charge and the exit
// dialog (disp_wizard). The wizard talks here to the real session of the
// board (BabySession on a store in memory): what it sends is read by the
// board's own code and what the board answers is read by the display's own
// parsers, so both ends are known to match.
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <unity.h>
#include <vector>

#include "baby_session.h"
#include "disp_command.h"
#include "disp_wizard.h"
#include "fake_baby_fs.h"
#include "fake_kv_store.h"
#include "protocol.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

using Step = DispWizard::Step;
using Note = DispWizard::Note;
using End  = DispWizard::End;

constexpr uint32_t kEpoch0 = 1796000000u;

// --- The board, and what the link of the display keeps of its answers ----------

uint32_t g_epoch = kEpoch0;
uint32_t boardNow(void)
{
  return g_epoch;
}

struct LinkCopy {
  DispReplyCounts counts = {};
  DispProfileList list   = {};
  DispProfileRange range = {0, false, 0, -10, -10, -10, true};
};
LinkCopy g_link;
bool g_board_mute = false; // the answers of the board are lost
std::vector<std::string> g_to_board; // every order, in order

void boardSend(const char *line)
{
  if (g_board_mute) {
    return;
  }
  std::string l(line);
  if (!l.empty() && l.back() == '\n') {
    l.pop_back();
  }
  uint32_t ack = 0;
  DispProfileList list{};
  DispProfileRange range{};
  if (dispParseProfileList(l.c_str(), &list)) {
    g_link.list = list;
    g_link.counts.list++;
  } else if (dispParseProfileAck(l.c_str(), &ack)) {
    g_link.counts.ack_value = ack;
    g_link.counts.ack++;
  } else if (dispParseProfileRange(l.c_str(), &range)) {
    g_link.range = range;
    g_link.counts.range++;
  } else {
    TEST_FAIL_MESSAGE("an answer of the board the display cannot read");
  }
}

struct Rig {
  FakeKvStore kv;
  FakeBabyFs fs;
  std::unique_ptr<BabyStore> store;
  std::unique_ptr<BabySession> session;
  DispWizard wiz;
  uint32_t now = 1000;

  Rig()
  {
    g_epoch      = kEpoch0;
    g_link       = LinkCopy{};
    g_board_mute = false;
    g_to_board.clear();
    store = std::make_unique<BabyStore>(kv, fs, boardNow);
    store->init();
    session = std::make_unique<BabySession>(*store, boardSend);
    session->begin(false);
  }
  DispWizIn in() const { return DispWizIn{now, g_link.counts}; }
  // Hands the orders of the wizard to the board, then lets the wizard see
  // what came back.
  void pump(uint32_t advance_ms = 200)
  {
    char line[DispWizard::kLineMax];
    while (wiz.takeOrder(line, sizeof(line))) {
      g_to_board.emplace_back(line);
      session->handleLine(line);
    }
    now += advance_ms;
    wiz.poll(in(), g_link.list, g_link.range);
  }
  // A baby registered before the test, straight on the board.
  uint32_t baby(const char *name, unsigned gest)
  {
    char l[64];
    snprintf(l, sizeof(l), "HMI,PROFILE_NEW,%s,%u", name, gest);
    return session->handleLine(l).seq;
  }
  void openAir() { wiz.open(DispWizTarget::Air, 0, in()); }
};

DispState stateOf(int act, int photo, uint32_t active)
{
  DispState s    = {};
  s.actuation    = act;
  s.phototherapy = photo;
  s.activeSeq    = active;
  s.controlMode  = 1;
  return s;
}

} // namespace

// --- The set point proposed -------------------------------------------------------

void test_the_proposal_lands_on_the_grid_of_the_display(void)
{
  // What the current display applies as it comes: below the minimum, or off
  // the 0.2 step.
  TEST_ASSERT_EQUAL(300, dispWizardAirSetpoint(298));
  TEST_ASSERT_EQUAL(300, dispWizardAirSetpoint(299));
  TEST_ASSERT_EQUAL(300, dispWizardAirSetpoint(300));
  TEST_ASSERT_EQUAL(300, dispWizardAirSetpoint(301)); // half way: the lower one
  TEST_ASSERT_EQUAL(332, dispWizardAirSetpoint(332));
  TEST_ASSERT_EQUAL(332, dispWizardAirSetpoint(333));
  TEST_ASSERT_EQUAL(334, dispWizardAirSetpoint(334));
  TEST_ASSERT_EQUAL(354, dispWizardAirSetpoint(355));
  TEST_ASSERT_EQUAL(370, dispWizardAirSetpoint(370));
  TEST_ASSERT_EQUAL(370, dispWizardAirSetpoint(385));
  TEST_ASSERT_EQUAL(300, dispWizardAirSetpoint(-10));
  // Whatever the board proposes, the command builder takes the result.
  DispState s = stateOf(0, 0, 0);
  for (int mid = 280; mid <= 400; mid++) {
    const int sp = dispWizardAirSetpoint(mid);
    TEST_ASSERT_TRUE(sp >= kDispAirMinTenths && sp <= kDispAirMaxTenths);
    if (mid >= kDispAirMinTenths && mid <= kDispAirMaxTenths) {
      TEST_ASSERT_INT_WITHIN(1, mid, sp); // never more than 0.1 away
      TEST_ASSERT_TRUE(sp <= mid);        // never more heat than proposed
    }
    DispIntent i = {};
    i.kind       = DispIntentKind::TemperatureOn;
    i.air_tenths = sp;
    char line[DispCommandSender::kLineMax];
    TEST_ASSERT_EQUAL(DispBuild::Ok, dispBuildCommand(&s, 0, i, line, sizeof(line)));
  }
}

void test_what_runs_and_for_whom(void)
{
  TEST_ASSERT_FALSE(dispAnyTherapy(stateOf(0, 0, 4)));
  TEST_ASSERT_TRUE(dispAnyTherapy(stateOf(1, 0, 0)));
  TEST_ASSERT_TRUE(dispAnyTherapy(stateOf(2, 0, 0)));
  TEST_ASSERT_TRUE(dispAnyTherapy(stateOf(0, 1, 0)));
  // A baby in charge counts only while something runs.
  TEST_ASSERT_EQUAL_UINT32(0, dispLiveBaby(stateOf(0, 0, 4)));
  TEST_ASSERT_EQUAL_UINT32(4, dispLiveBaby(stateOf(2, 0, 4)));
  TEST_ASSERT_EQUAL_UINT32(0, dispLiveBaby(stateOf(2, 0, 0)));

  DispState s = stateOf(0, 0, 0);
  TEST_ASSERT_EQUAL(DispWizTarget::Air, dispWizardThermalTarget(s));
  s.controlMode     = 0;
  s.skinModeEnabled = 1;
  s.skinProbeState  = SKIN_PROBE_VALID;
  TEST_ASSERT_EQUAL(DispWizTarget::Skin, dispWizardThermalTarget(s));
  s.skinProbeState = SKIN_PROBE_NOT_CONNECTED; // probe gone: by air
  TEST_ASSERT_EQUAL(DispWizTarget::Air, dispWizardThermalTarget(s));
  s.skinProbeState  = SKIN_PROBE_VALID;
  s.skinModeEnabled = 0;
  TEST_ASSERT_EQUAL(DispWizTarget::Air, dispWizardThermalTarget(s));
}

void test_the_age_of_the_baby_in_charge(void)
{
  DispBabyAge a = dispBabyAge(true, 3, 0);
  TEST_ASSERT_TRUE(a.known);
  TEST_ASSERT_EQUAL(3, a.life_days);
  a = dispBabyAge(true, 3, 2 * 86400u + 86399u);
  TEST_ASSERT_EQUAL(5, a.life_days);
  TEST_ASSERT_FALSE(dispBabyAge(false, 3, 0).known);
  TEST_ASSERT_FALSE(dispBabyAge(true, 3, 366u * 86400u).known);

  char t[48];
  const char *fa = "CGA %u+%u - %sd", *fg = "GA %u wk", *fd = "%sd old";
  dispFmtBabyDetail(30, dispBabyAge(true, 10, 0), fa, fg, fd, t, sizeof(t));
  TEST_ASSERT_EQUAL_STRING("CGA 31+3 - 10d", t);
  dispFmtBabyDetail(30, dispBabyAge(false, 0, 0), fa, fg, fd, t, sizeof(t));
  TEST_ASSERT_EQUAL_STRING("GA 30 wk", t);
  dispFmtBabyDetail(0, dispBabyAge(true, 120, 0), fa, fg, fd, t, sizeof(t));
  TEST_ASSERT_EQUAL_STRING("99+d old", t);
  dispFmtBabyDetail(0, dispBabyAge(false, 0, 0), fa, fg, fd, t, sizeof(t));
  TEST_ASSERT_EQUAL_STRING("", t);
}

// --- Exit dialog --------------------------------------------------------------------

void test_the_exit_dialog_is_offered_when_the_last_therapy_stops(void)
{
  DispExitWatch w;
  TEST_ASSERT_EQUAL_UINT32(0, w.update(false, 0, false, 0));
  TEST_ASSERT_EQUAL_UINT32(0, w.update(true, 7, false, 1000));
  TEST_ASSERT_EQUAL_UINT32(0, w.update(true, 7, false, 9000));
  // The board says "nothing on" and "nobody in charge" in the same state.
  TEST_ASSERT_EQUAL_UINT32(7, w.update(false, 0, false, 9200));
  TEST_ASSERT_EQUAL_UINT32(0, w.update(false, 0, false, 9400)); // once
}

void test_the_exit_dialog_is_not_offered(void)
{
  { // on for less than 5 s
    DispExitWatch w;
    w.update(false, 0, false, 0);
    w.update(true, 7, false, 1000);
    TEST_ASSERT_EQUAL_UINT32(0, w.update(false, 0, false, 5900));
  }
  { // nobody in charge
    DispExitWatch w;
    w.update(false, 0, false, 0);
    w.update(true, 0, false, 1000);
    TEST_ASSERT_EQUAL_UINT32(0, w.update(false, 0, false, 60000));
  }
  { // a HIGH alarm takes the screen; it is not offered later either
    DispExitWatch w;
    w.update(false, 0, false, 0);
    w.update(true, 7, false, 1000);
    TEST_ASSERT_EQUAL_UINT32(0, w.update(false, 0, true, 60000));
    TEST_ASSERT_EQUAL_UINT32(0, w.update(false, 0, false, 61000));
  }
  { // the baby was discharged while the therapy ran
    DispExitWatch w;
    w.update(false, 0, false, 0);
    w.update(true, 7, false, 1000);
    w.update(true, 0, false, 30000);
    TEST_ASSERT_EQUAL_UINT32(0, w.update(false, 0, false, 60000));
  }
  { // one of two therapies stops: nothing; the display starts with one on
    DispExitWatch w;
    TEST_ASSERT_EQUAL_UINT32(0, w.update(true, 7, false, 500));
    TEST_ASSERT_EQUAL_UINT32(0, w.update(true, 7, false, 3000));
    TEST_ASSERT_EQUAL_UINT32(7, w.update(false, 0, false, 6000));
  }
  { // across the wrap of the clock
    DispExitWatch w;
    w.update(false, 0, false, 0xFFFFF000u);
    w.update(true, 7, false, 0xFFFFFF00u);
    TEST_ASSERT_EQUAL_UINT32(7, w.update(false, 0, false, 0x00002000u));
  }
}

// --- The wizard ------------------------------------------------------------------------

void test_a_new_baby_gets_a_proposed_set_point(void)
{
  Rig r;
  r.openAir();
  TEST_ASSERT_EQUAL(Step::LoadingList, r.wiz.step());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Choose, r.wiz.step());
  TEST_ASSERT_EQUAL(0, r.wiz.list().n);
  r.wiz.newBaby();
  TEST_ASSERT_EQUAL(Step::Name, r.wiz.step());
  r.wiz.submitName("  ");
  TEST_ASSERT_EQUAL(Note::EnterName, r.wiz.takeNote());
  r.wiz.submitName(" ANA ");
  TEST_ASSERT_EQUAL(Step::Sex, r.wiz.step());
  r.wiz.pickSex(kDispSexGirl);
  r.wiz.submitGest("45", r.in());
  TEST_ASSERT_EQUAL(Note::GestRange, r.wiz.takeNote());
  TEST_ASSERT_EQUAL(Step::Gest, r.wiz.step());
  // Nothing was sent so far: the baby exists on the board only from here.
  TEST_ASSERT_EQUAL_UINT32(0, r.session->wizardSeq());
  r.wiz.submitGest("30", r.in());
  TEST_ASSERT_EQUAL(Step::WaitNewAck, r.wiz.step());
  TEST_ASSERT_FALSE(r.wiz.identified());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Weight, r.wiz.step());
  TEST_ASSERT_TRUE(r.wiz.identified());
  TEST_ASSERT_EQUAL_UINT32(1, r.wiz.seq());
  TEST_ASSERT_EQUAL_STRING("ANA", r.wiz.name());
  r.wiz.submitWeight("399", r.in());
  TEST_ASSERT_EQUAL(Note::WeightRange, r.wiz.takeNote());
  r.wiz.submitWeight("1500", r.in());
  TEST_ASSERT_EQUAL(Step::WaitRange, r.wiz.step());
  r.pump();
  // The sex went to the board with the ACK, the weight after it.
  TEST_ASSERT_EQUAL(2, r.store->findBySeq(1)->sex);
  TEST_ASSERT_EQUAL(1500, r.store->findBySeq(1)->weightGrams);
  TEST_ASSERT_EQUAL(Step::Summary, r.wiz.step());
  TEST_ASSERT_TRUE(r.wiz.hasRange());
  TEST_ASSERT_TRUE(r.wiz.ageAnswered());
  TEST_ASSERT_EQUAL(0, r.wiz.ageDays());
  const int sp = r.wiz.proposalTenths();
  TEST_ASSERT_EQUAL(dispWizardAirSetpoint(r.wiz.range().mid_tenths), sp);
  TEST_ASSERT_TRUE(sp >= kDispAirMinTenths && sp <= kDispAirMaxTenths && sp % 2 == 0);
  r.wiz.apply();
  TEST_ASSERT_EQUAL(End::Start, r.wiz.end());
  TEST_ASSERT_TRUE(r.wiz.proposed());
  TEST_ASSERT_FALSE(r.wiz.isOpen());
  TEST_ASSERT_EQUAL(Note::None, r.wiz.takeNote());
  // The therapy goes on: that baby is in charge.
  r.pump();
  r.session->onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(1, r.store->activeSeq());
}

void test_a_baby_of_the_list_for_the_humidity_ends_at_the_ack(void)
{
  Rig r;
  r.baby("UNO", 30);
  const uint32_t dos = r.baby("DOS", 34);
  r.session->handleLine("HMI,PROFILE_SELECT,0");
  g_link = LinkCopy{};
  r.wiz.open(DispWizTarget::Humidity, 0, r.in());
  r.pump();
  TEST_ASSERT_EQUAL(2, r.wiz.list().n);
  r.wiz.pickBaby(5, r.in()); // not a row
  TEST_ASSERT_EQUAL(Step::Choose, r.wiz.step());
  r.wiz.pickBaby(1, r.in());
  TEST_ASSERT_EQUAL(Step::WaitSelectAck, r.wiz.step());
  r.pump();
  // No weight, no range, no summary: the therapy starts.
  TEST_ASSERT_EQUAL(End::Start, r.wiz.end());
  TEST_ASSERT_FALSE(r.wiz.proposed());
  TEST_ASSERT_TRUE(r.wiz.identified());
  TEST_ASSERT_EQUAL_UINT32(dos, r.wiz.seq());
  TEST_ASSERT_EQUAL_STRING("DOS", r.wiz.name());
  TEST_ASSERT_EQUAL(34, r.wiz.gestWeeks());
  r.session->onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(dos, r.store->activeSeq());
}

// The current display forgets the baby on SKIP but the board goes on
// crediting the therapy to the baby of the wizard before.
void test_skip_tells_the_board_nobody_was_chosen(void)
{
  Rig r;
  const uint32_t antes = r.baby("ANTES", 30);
  r.session->onCommand(true);
  r.session->onCommand(false);
  TEST_ASSERT_EQUAL_UINT32(antes, r.session->wizardSeq());
  r.openAir();
  r.pump();
  r.wiz.skip();
  TEST_ASSERT_EQUAL(End::Start, r.wiz.end());
  TEST_ASSERT_FALSE(r.wiz.proposed());
  TEST_ASSERT_FALSE(r.wiz.identified());
  r.pump();
  TEST_ASSERT_EQUAL_STRING("HMI,PROFILE_SELECT,0", g_to_board.back().c_str());
  r.session->onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(0, r.store->activeSeq());
}

void test_skip_after_a_baby_was_half_chosen_is_for_nobody(void)
{
  Rig r;
  r.baby("UNO", 30);
  r.openAir();
  r.pump();
  r.wiz.pickBaby(0, r.in());
  r.wiz.skip(); // before the ACK: not identified
  TEST_ASSERT_FALSE(r.wiz.identified());
  r.pump();
  r.session->onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(0, r.store->activeSeq());
}

void test_skip_after_the_ack_keeps_the_baby(void)
{
  Rig r;
  const uint32_t uno = r.baby("UNO", 30);
  r.openAir();
  r.pump();
  r.wiz.pickBaby(0, r.in());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Weight, r.wiz.step());
  const size_t sent = g_to_board.size();
  r.wiz.skip();
  r.pump();
  TEST_ASSERT_EQUAL_size_t(sent, g_to_board.size()); // nothing more to the board
  TEST_ASSERT_EQUAL(End::Start, r.wiz.end());
  TEST_ASSERT_FALSE(r.wiz.proposed()); // in manual
  TEST_ASSERT_TRUE(r.wiz.identified());
  r.session->onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(uno, r.store->activeSeq());
}

void test_cancel_gives_the_board_back_nobody(void)
{
  Rig r;
  r.baby("UNO", 30);
  r.session->handleLine("HMI,PROFILE_SELECT,0");
  r.openAir();
  r.pump();
  r.wiz.pickBaby(0, r.in());
  r.pump();
  TEST_ASSERT_EQUAL_UINT32(1, r.session->wizardSeq());
  r.wiz.cancel();
  TEST_ASSERT_EQUAL(End::Cancelled, r.wiz.end());
  TEST_ASSERT_FALSE(r.wiz.identified());
  r.pump();
  TEST_ASSERT_EQUAL_UINT32(0, r.session->wizardSeq());
  // A therapy switched on later without the wizard is for nobody.
  r.session->onCommand(true);
  TEST_ASSERT_EQUAL_UINT32(0, r.store->activeSeq());
}

void test_cancel_before_anything_was_sent_sends_nothing(void)
{
  Rig r;
  r.openAir();
  r.pump();
  const size_t sent = g_to_board.size();
  r.wiz.newBaby();
  r.wiz.submitName("ANA");
  r.wiz.cancel();
  r.pump();
  TEST_ASSERT_EQUAL_size_t(sent, g_to_board.size());
}

void test_with_a_baby_in_charge_the_choice_is_skipped(void)
{
  Rig r;
  const uint32_t uno = r.baby("UNO", 30);
  r.baby("DOS", 31);
  r.session->handleLine("HMI,PROFILE_SELECT,1");
  r.session->onCommand(true); // the humidity runs for UNO
  TEST_ASSERT_EQUAL_UINT32(uno, r.store->activeSeq());
  r.session->handleLine("HMI,PROFILE_SELECT,2"); // something left the board pointing elsewhere
  g_link = LinkCopy{};
  r.wiz.open(DispWizTarget::Air, uno, r.in());
  TEST_ASSERT_EQUAL(Step::WaitSelectAck, r.wiz.step());
  TEST_ASSERT_TRUE(r.wiz.identified());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Weight, r.wiz.step());
  TEST_ASSERT_EQUAL_UINT32(uno, r.session->wizardSeq());
  // Cancelled: the board keeps pointing at the baby in charge.
  r.wiz.cancel();
  r.pump();
  TEST_ASSERT_EQUAL_STRING("HMI,PROFILE_SELECT,1", g_to_board.back().c_str());
  TEST_ASSERT_EQUAL_UINT32(uno, r.session->wizardSeq());
}

// The current display lets NEW BABY through and the board archives one of the
// other active babies as "unknown".
void test_new_baby_with_three_active_is_refused(void)
{
  Rig r;
  r.baby("UNO", 30);
  r.baby("DOS", 30);
  r.baby("TRES", 30);
  r.openAir();
  r.pump();
  TEST_ASSERT_EQUAL(3, r.wiz.list().n);
  r.wiz.newBaby();
  TEST_ASSERT_EQUAL(Note::ThreeActive, r.wiz.takeNote());
  TEST_ASSERT_EQUAL(Step::Choose, r.wiz.step());
  r.wiz.skip(); // the therapy can still be started
  TEST_ASSERT_EQUAL(End::Start, r.wiz.end());
}

void test_without_the_list_the_choice_is_empty_and_no_baby_is_made(void)
{
  Rig r;
  g_board_mute = true;
  r.openAir();
  r.pump(1900);
  TEST_ASSERT_EQUAL(Step::LoadingList, r.wiz.step());
  r.pump(200); // 2 s: asked once more
  TEST_ASSERT_EQUAL(Step::LoadingList, r.wiz.step());
  TEST_ASSERT_EQUAL(Note::None, r.wiz.takeNote());
  r.pump(2100);
  TEST_ASSERT_EQUAL(Step::Choose, r.wiz.step());
  TEST_ASSERT_EQUAL(Note::ListFailed, r.wiz.takeNote());
  TEST_ASSERT_EQUAL_size_t(2, g_to_board.size());
  r.wiz.newBaby();
  TEST_ASSERT_EQUAL(Note::NoBoard, r.wiz.takeNote());
  TEST_ASSERT_EQUAL(Step::Choose, r.wiz.step());
  r.wiz.skip(); // SKIP still starts the therapy
  TEST_ASSERT_EQUAL(End::Start, r.wiz.end());
}

// The answer to PROFILE_NEW is lost: the baby exists. The list is asked
// again and shows it, so it is picked and not made twice.
void test_a_new_baby_without_answer_is_looked_for_in_the_list(void)
{
  Rig r;
  r.openAir();
  r.pump();
  r.wiz.newBaby();
  r.wiz.submitName("ANA");
  r.wiz.pickSex(kDispSexNotRecorded);
  g_board_mute = true;
  r.wiz.submitGest("30", r.in());
  r.pump(2900);
  TEST_ASSERT_EQUAL(Step::WaitNewAck, r.wiz.step());
  g_board_mute = false;
  r.pump(200);
  TEST_ASSERT_EQUAL(Note::NoBoard, r.wiz.takeNote());
  TEST_ASSERT_EQUAL(Step::LoadingList, r.wiz.step());
  TEST_ASSERT_FALSE(r.wiz.identified());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Choose, r.wiz.step());
  TEST_ASSERT_EQUAL(1, r.wiz.list().n);
  TEST_ASSERT_EQUAL_STRING("ANA", r.wiz.list().b[0].name);
}

void test_a_baby_that_is_gone_is_refused_and_the_list_asked_again(void)
{
  Rig r;
  r.baby("UNO", 30);
  r.openAir();
  r.pump();
  r.session->handleLine("HMI,PROFILE_DISCHARGE,1,1,0"); // discharged elsewhere meanwhile
  r.wiz.pickBaby(0, r.in());
  r.pump();
  TEST_ASSERT_EQUAL(Note::Refused, r.wiz.takeNote());
  TEST_ASSERT_FALSE(r.wiz.identified());
  TEST_ASSERT_EQUAL(Step::LoadingList, r.wiz.step());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Choose, r.wiz.step());
  TEST_ASSERT_EQUAL(0, r.wiz.list().n);
}

void test_answers_to_other_orders_are_not_taken(void)
{
  Rig r;
  r.baby("UNO", 30);
  r.baby("DOS", 30);
  r.openAir();
  r.pump();
  r.wiz.pickBaby(0, r.in());
  // An ACK for another baby arrives first (another screen's order).
  g_link.counts.ack_value = 2;
  g_link.counts.ack++;
  r.now += 100;
  r.wiz.poll(r.in(), g_link.list, g_link.range);
  TEST_ASSERT_EQUAL(Step::WaitSelectAck, r.wiz.step());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Weight, r.wiz.step());
  TEST_ASSERT_EQUAL_UINT32(1, r.wiz.seq());

  // A range for another baby is not this baby's range.
  r.wiz.submitWeight("1500", r.in());
  g_link.range     = DispProfileRange{2, true, 1, 350, 360, 355, false};
  g_link.counts.range++;
  r.now += 100;
  r.wiz.poll(r.in(), g_link.list, g_link.range);
  TEST_ASSERT_EQUAL(Step::WaitRange, r.wiz.step());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Summary, r.wiz.step());
  TEST_ASSERT_EQUAL_UINT32(1, r.wiz.range().seq);
}

void test_a_weight_without_answer_goes_back_to_the_weight(void)
{
  Rig r;
  r.baby("UNO", 30);
  r.openAir();
  r.pump();
  r.wiz.pickBaby(0, r.in());
  r.pump();
  g_board_mute = true;
  r.wiz.submitWeight("1500", r.in());
  r.pump(3100);
  TEST_ASSERT_EQUAL(Note::NoBoard, r.wiz.takeNote());
  TEST_ASSERT_EQUAL(Step::Weight, r.wiz.step());
  TEST_ASSERT_FALSE(r.wiz.hasRange());
}

void test_no_weight_means_no_proposal(void)
{
  Rig r;
  r.baby("UNO", 30);
  r.openAir();
  r.pump();
  r.wiz.pickBaby(0, r.in());
  r.pump();
  r.wiz.noWeight(r.in());
  r.pump();
  TEST_ASSERT_EQUAL_STRING("HMI,PROFILE_WEIGHT,1,SKIP", g_to_board.back().c_str());
  TEST_ASSERT_EQUAL(Step::Summary, r.wiz.step());
  TEST_ASSERT_FALSE(r.wiz.hasRange());
  TEST_ASSERT_EQUAL(0, r.wiz.proposalTenths());
  r.wiz.apply();
  TEST_ASSERT_EQUAL(End::Start, r.wiz.end());
  TEST_ASSERT_FALSE(r.wiz.proposed()); // in manual
}

void test_by_skin_the_range_is_shown_but_never_applied(void)
{
  Rig r;
  r.baby("UNO", 30);
  r.wiz.open(DispWizTarget::Skin, 0, r.in());
  r.pump();
  r.wiz.pickBaby(0, r.in());
  r.pump();
  r.wiz.submitWeight("1500", r.in());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Summary, r.wiz.step());
  TEST_ASSERT_TRUE(r.wiz.hasRange());
  r.wiz.apply();
  TEST_ASSERT_EQUAL(End::Start, r.wiz.end());
  TEST_ASSERT_FALSE(r.wiz.proposed()); // the skin set point is fixed
}

void test_a_board_without_time_asks_for_the_age(void)
{
  Rig r;
  g_epoch = 0; // the board has no time: it cannot tell the age
  r.openAir();
  r.pump();
  r.wiz.newBaby();
  r.wiz.submitName("SIN HORA");
  r.wiz.pickSex(kDispSexBoy);
  r.wiz.submitGest("32", r.in());
  r.pump();
  r.wiz.submitWeight("1800", r.in());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Age, r.wiz.step());
  TEST_ASSERT_FALSE(r.wiz.ageAnswered());
  r.wiz.submitAge("400", r.in());
  TEST_ASSERT_EQUAL(Note::AgeRange, r.wiz.takeNote());
  // The answer to the age is lost: back to the age, not to the weight.
  g_board_mute = true;
  r.wiz.submitAge("5", r.in());
  r.pump(3100);
  TEST_ASSERT_EQUAL(Note::NoBoard, r.wiz.takeNote());
  TEST_ASSERT_EQUAL(Step::Age, r.wiz.step());
  g_board_mute = false;
  r.wiz.submitAge("5", r.in());
  r.pump();
  TEST_ASSERT_EQUAL(Step::Summary, r.wiz.step());
  TEST_ASSERT_TRUE(r.wiz.ageAnswered());
  TEST_ASSERT_EQUAL(5, r.wiz.ageDays());
  TEST_ASSERT_TRUE(r.wiz.hasRange());
  r.wiz.back(); // no way back from the summary
  TEST_ASSERT_EQUAL(Step::Summary, r.wiz.step());
}

void test_back_and_touches_out_of_step(void)
{
  Rig r;
  r.openAir();
  r.wiz.newBaby(); // still loading: ignored
  TEST_ASSERT_EQUAL(Step::LoadingList, r.wiz.step());
  r.pump();
  r.wiz.apply(); // not the summary: ignored
  TEST_ASSERT_EQUAL(Step::Choose, r.wiz.step());
  r.wiz.newBaby();
  r.wiz.submitName("ANA");
  r.wiz.pickSex(kDispSexGirl);
  TEST_ASSERT_EQUAL(Step::Gest, r.wiz.step());
  r.wiz.back();
  TEST_ASSERT_EQUAL(Step::Sex, r.wiz.step());
  r.wiz.back();
  TEST_ASSERT_EQUAL(Step::Name, r.wiz.step());
  TEST_ASSERT_EQUAL_STRING("ANA", r.wiz.name()); // what was typed is still there
  r.wiz.back();
  TEST_ASSERT_EQUAL(Step::Choose, r.wiz.step());
  r.wiz.cancel();
  r.wiz.skip(); // closed: ignored
  TEST_ASSERT_EQUAL(End::Cancelled, r.wiz.end());
  r.wiz.acknowledgeEnd();
  TEST_ASSERT_EQUAL(End::None, r.wiz.end());
}

void test_the_waits_survive_the_wrap_of_the_clock(void)
{
  Rig r;
  r.baby("UNO", 30);
  r.now = 0xFFFFFF00u;
  r.openAir();
  r.pump();
  r.wiz.pickBaby(0, r.in());
  g_board_mute = true;
  r.pump(0);
  r.pump(2000); // past the wrap, not yet 3 s
  TEST_ASSERT_EQUAL(Step::WaitSelectAck, r.wiz.step());
  r.pump(1100);
  TEST_ASSERT_EQUAL(Note::NoBoard, r.wiz.takeNote());
  TEST_ASSERT_EQUAL(Step::LoadingList, r.wiz.step());
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_proposal_lands_on_the_grid_of_the_display);
  RUN_TEST(test_what_runs_and_for_whom);
  RUN_TEST(test_the_age_of_the_baby_in_charge);
  RUN_TEST(test_the_exit_dialog_is_offered_when_the_last_therapy_stops);
  RUN_TEST(test_the_exit_dialog_is_not_offered);
  RUN_TEST(test_a_new_baby_gets_a_proposed_set_point);
  RUN_TEST(test_a_baby_of_the_list_for_the_humidity_ends_at_the_ack);
  RUN_TEST(test_skip_tells_the_board_nobody_was_chosen);
  RUN_TEST(test_skip_after_a_baby_was_half_chosen_is_for_nobody);
  RUN_TEST(test_skip_after_the_ack_keeps_the_baby);
  RUN_TEST(test_cancel_gives_the_board_back_nobody);
  RUN_TEST(test_cancel_before_anything_was_sent_sends_nothing);
  RUN_TEST(test_with_a_baby_in_charge_the_choice_is_skipped);
  RUN_TEST(test_new_baby_with_three_active_is_refused);
  RUN_TEST(test_without_the_list_the_choice_is_empty_and_no_baby_is_made);
  RUN_TEST(test_a_new_baby_without_answer_is_looked_for_in_the_list);
  RUN_TEST(test_a_baby_that_is_gone_is_refused_and_the_list_asked_again);
  RUN_TEST(test_answers_to_other_orders_are_not_taken);
  RUN_TEST(test_a_weight_without_answer_goes_back_to_the_weight);
  RUN_TEST(test_no_weight_means_no_proposal);
  RUN_TEST(test_by_skin_the_range_is_shown_but_never_applied);
  RUN_TEST(test_a_board_without_time_asks_for_the_age);
  RUN_TEST(test_back_and_touches_out_of_step);
  RUN_TEST(test_the_waits_survive_the_wrap_of_the_clock);
  return UNITY_END();
}
