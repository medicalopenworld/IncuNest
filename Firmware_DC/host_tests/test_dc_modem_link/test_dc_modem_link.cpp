// The 2G link of the motherBoard, pure part (E1.4).
#include <unity.h>

#include "modem_link.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

// Drives the machine as the task does: each action is "carried out" by the
// modem described here, and its result goes into the next step.
struct Rig {
  ModemLink link;
  uint32_t now = 1000;
  bool answers = true;                  // the modem answers AT
  ModemSim sim = ModemSim::Ready;
  int reg      = kModemRegHome;
  bool dial_ok = true;                  // the dial command is accepted
  size_t good_apn = 0;                  // PPP comes up only with this one; >= count: never
  bool ppp     = false;
  bool powered = false;
  ModemDo done = ModemDo::Nothing;
  bool ok      = false;
  unsigned power_on = 0, power_cut = 0, dials = 0, hangups = 0;
  size_t last_apn = 99;

  Rig() { modemLinkInit(&link, now); }

  void step(uint32_t ms)
  {
    now += ms;
    ModemLinkIn in = {};
    in.now_ms   = now;
    in.done     = done;
    in.ok       = ok;
    in.sim      = sim;
    in.reg_stat = reg;
    in.ppp_up   = ppp;
    const ModemLinkOut out = modemLinkStep(&link, in);
    done = out.action;
    ok   = false;
    switch (out.action) {
    case ModemDo::PowerOn:  powered = true; power_on++; break;
    case ModemDo::PowerCut: powered = false; ppp = false; power_cut++; break;
    case ModemDo::Sync:     ok = answers; break;
    case ModemDo::Dial:
      dials++;
      last_apn = out.apn_index;
      ok       = dial_ok;
      ppp      = dial_ok && out.apn_index == good_apn;
      break;
    case ModemDo::HangUp:   ppp = false; hangups++; break;
    default: break;
    }
  }

  void run(uint32_t total_ms, uint32_t every_ms = 200)
  {
    for (uint32_t t = 0; t < total_ms; t += every_ms) step(every_ms);
  }

  bool runUntil(ModemPhase phase, uint32_t limit_ms)
  {
    for (uint32_t t = 0; t < limit_ms; t += 200) {
      step(200);
      if (link.phase == phase) return true;
    }
    return false;
  }
};

void test_goes_online_with_the_first_apn(void)
{
  Rig r;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Online, 20000));
  TEST_ASSERT_EQUAL_UINT(1, r.power_on);
  TEST_ASSERT_EQUAL_UINT(1, r.dials);
  TEST_ASSERT_EQUAL_UINT(0, r.last_apn);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemFault::None), static_cast<int>(r.link.fault));
  TEST_ASSERT_EQUAL_UINT32(1, r.link.onlines);
}

void test_waits_off_at_least_two_seconds_before_the_first_power_on(void)
{
  Rig r;
  r.run(1800);
  TEST_ASSERT_EQUAL_UINT(0, r.power_on);
  r.run(400);
  TEST_ASSERT_EQUAL_UINT(1, r.power_on);
}

void test_a_dead_modem_is_switched_off_after_45_s(void)
{
  Rig r;
  r.answers = false;
  r.run(2200);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemPhase::Boot), static_cast<int>(r.link.phase));
  r.run(44000);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemPhase::Boot), static_cast<int>(r.link.phase));
  r.run(1500);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemPhase::Off), static_cast<int>(r.link.phase));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemFault::NoAnswer), static_cast<int>(r.link.fault));
  TEST_ASSERT_EQUAL_UINT(1, r.power_cut);
  TEST_ASSERT_FALSE(r.powered);
}

void test_no_sim(void)
{
  Rig r;
  r.sim = ModemSim::Unknown;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Sim, 10000));
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 16000));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemFault::NoSim), static_cast<int>(r.link.fault));
}

void test_a_sim_that_asks_for_a_pin_stops_at_once_and_no_dial(void)
{
  Rig r;
  r.sim = ModemSim::PinNeeded;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Sim, 10000));
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 2000));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemFault::PinNeeded), static_cast<int>(r.link.fault));
  TEST_ASSERT_EQUAL_UINT(0, r.dials);
}

void test_refused_by_the_network_gives_up_after_a_minute(void)
{
  Rig r;
  r.reg = kModemRegDenied;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Network, 10000));
  r.run(58000);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemPhase::Network), static_cast<int>(r.link.phase));
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 6000));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemFault::Denied), static_cast<int>(r.link.fault));
  TEST_ASSERT_EQUAL_UINT(0, r.dials);
}

void test_a_refusal_followed_by_a_search_is_not_the_last_word(void)
{
  Rig r;
  r.reg = kModemRegDenied;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Network, 10000));
  r.run(50000);
  r.reg = 2; // searching again
  r.run(20000);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemPhase::Network), static_cast<int>(r.link.phase));
  r.reg = kModemRegRoaming;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Online, 10000));
}

void test_never_registered_is_no_network_after_two_minutes(void)
{
  Rig r;
  r.reg = 2;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Network, 10000));
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 125000));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemFault::NoNetwork), static_cast<int>(r.link.fault));
}

void test_the_third_apn_works(void)
{
  Rig r;
  r.good_apn = 2;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Online, 200000));
  TEST_ASSERT_EQUAL_UINT(3, r.dials);
  TEST_ASSERT_EQUAL_UINT(2, r.last_apn);
  TEST_ASSERT_EQUAL_UINT(2, r.hangups);
  TEST_ASSERT_EQUAL_UINT(0, r.power_cut);
}

void test_no_apn_works(void)
{
  Rig r;
  r.good_apn = 99;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Dial, 10000));
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 3 * (75000 + 10000) + 5000));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemFault::NoData), static_cast<int>(r.link.fault));
  TEST_ASSERT_EQUAL_UINT(3, r.dials);
}

void test_a_refused_dial_moves_on_without_waiting_75_s(void)
{
  Rig r;
  r.dial_ok = false;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Dial, 10000));
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 3 * 10000 + 5000));
  TEST_ASSERT_EQUAL_UINT(3, r.dials);
}

void test_the_wait_grows_and_tops_at_30_min(void)
{
  Rig r;
  r.answers = false;
  const uint32_t expected[] = {30000, 60000, 120000, 300000, 900000, 1800000, 1800000};
  for (uint32_t wait : expected) {
    TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Boot, 1900000));
    TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 50000));
    TEST_ASSERT_EQUAL_UINT32(wait, r.link.wait_ms);
    TEST_ASSERT_UINT32_WITHIN(250, wait, modemLinkRetryInMs(&r.link, r.now));
  }
}

void test_going_online_clears_the_wait(void)
{
  Rig r;
  r.answers = false;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Boot, 5000));
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 50000));
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Boot, 35000));
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 50000));
  TEST_ASSERT_EQUAL_UINT32(60000, r.link.wait_ms);
  r.answers = true;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Online, 90000));
  TEST_ASSERT_EQUAL_UINT32(0, r.link.fails);
  r.answers = false;
  r.ppp     = false; // the link falls, and the modem is gone
  r.reg     = kModemRegUnknown;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 130000));
  TEST_ASSERT_EQUAL_UINT32(30000, r.link.wait_ms);
}

void test_a_lost_link_is_dialled_again_without_a_power_cut(void)
{
  Rig r;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Online, 20000));
  r.ppp = false;
  r.step(200);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemPhase::Network), static_cast<int>(r.link.phase));
  TEST_ASSERT_EQUAL_UINT32(1, r.link.drops);
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Online, 20000));
  TEST_ASSERT_EQUAL_UINT(0, r.power_cut);
  TEST_ASSERT_EQUAL_UINT(2, r.dials);
}

void test_online_one_late_answer_does_not_drop_the_link(void)
{
  Rig r;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Online, 20000));
  r.reg = kModemRegUnknown; // the modem does not answer the check
  r.run(100000);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemPhase::Online), static_cast<int>(r.link.phase));
  r.reg = 2; // explicit: not registered
  r.run(31000);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemPhase::Online), static_cast<int>(r.link.phase));
  r.run(31000);
  TEST_ASSERT_NOT_EQUAL(static_cast<int>(ModemPhase::Online), static_cast<int>(r.link.phase));
  TEST_ASSERT_EQUAL_UINT32(1, r.link.drops);
}

void test_the_clock_wrap_does_not_stall_the_machine(void)
{
  Rig r;
  r.now = 0xFFFFFFFFu - 3000;
  modemLinkInit(&r.link, r.now);
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Online, 20000));
}

void test_parsers(void)
{
  TEST_ASSERT_EQUAL(1, modemParseCreg("+CREG: 0,1"));
  TEST_ASSERT_EQUAL(5, modemParseCreg("\r\n+CREG: 0,5\r\n"));
  TEST_ASSERT_EQUAL(3, modemParseCreg("+CREG: 0,3"));
  TEST_ASSERT_EQUAL(kModemRegUnknown, modemParseCreg("ERROR"));
  TEST_ASSERT_EQUAL(kModemRegUnknown, modemParseCreg("+CREG: 0"));
  TEST_ASSERT_EQUAL(kModemRegUnknown, modemParseCreg(nullptr));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemSim::Ready), static_cast<int>(modemParseCpin("+CPIN: READY")));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemSim::PinNeeded), static_cast<int>(modemParseCpin("+CPIN: SIM PIN")));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemSim::PinNeeded), static_cast<int>(modemParseCpin("+CPIN: SIM PUK")));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemSim::Unknown), static_cast<int>(modemParseCpin("+CME ERROR: 10")));
  TEST_ASSERT_EQUAL_STRING("onomondo", modemApn(0));
  TEST_ASSERT_EQUAL_STRING("TM", modemApn(1));
  TEST_ASSERT_EQUAL_STRING("iot.truphone.com", modemApn(2));
}

} // namespace

void test_what_the_display_shows(void)
{
  Rig r;
  TEST_ASSERT_EQUAL(static_cast<int>(ModemShown::Off), static_cast<int>(modemLinkShown(false, &r.link)));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemShown::Starting), static_cast<int>(modemLinkShown(true, &r.link)));
  r.reg = kModemRegDenied;
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Network, 10000));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemShown::Starting), static_cast<int>(modemLinkShown(true, &r.link)));
  TEST_ASSERT_TRUE(r.runUntil(ModemPhase::Off, 70000));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemShown::Denied), static_cast<int>(modemLinkShown(true, &r.link)));
  // The reason stays while the next try runs, until the link is up.
  r.run(40000);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemShown::Denied), static_cast<int>(modemLinkShown(true, &r.link)));
  r.reg = kModemRegHome;
  r.run(120000);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemPhase::Online), static_cast<int>(r.link.phase));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemShown::Online), static_cast<int>(modemLinkShown(true, &r.link)));

  Rig pin;
  pin.sim = ModemSim::PinNeeded;
  TEST_ASSERT_TRUE(pin.runUntil(ModemPhase::Sim, 10000));
  TEST_ASSERT_TRUE(pin.runUntil(ModemPhase::Off, 2000));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemShown::PinNeeded), static_cast<int>(modemLinkShown(true, &pin.link)));
  TEST_ASSERT_EQUAL(static_cast<int>(ModemShown::Off), static_cast<int>(modemLinkShown(true, nullptr)));
}

void test_bars_from_csq(void)
{
  TEST_ASSERT_EQUAL(-1, modemLinkBars(-1));
  TEST_ASSERT_EQUAL(-1, modemLinkBars(99));
  TEST_ASSERT_EQUAL(-1, modemLinkBars(32));
  TEST_ASSERT_EQUAL(0, modemLinkBars(0));
  TEST_ASSERT_EQUAL(0, modemLinkBars(1));
  TEST_ASSERT_EQUAL(1, modemLinkBars(2));
  TEST_ASSERT_EQUAL(1, modemLinkBars(9));
  TEST_ASSERT_EQUAL(2, modemLinkBars(10));
  TEST_ASSERT_EQUAL(3, modemLinkBars(15));
  TEST_ASSERT_EQUAL(3, modemLinkBars(19));
  TEST_ASSERT_EQUAL(4, modemLinkBars(20));
  TEST_ASSERT_EQUAL(4, modemLinkBars(31));
}

void test_the_clock_of_the_network()
{
  uint32_t epoch = 1;
  int q          = 99;
  TEST_ASSERT_TRUE(modemParseCclk("+CCLK: \"26/12/22,10:41:07+04\"", &epoch, &q));
  TEST_ASSERT_EQUAL_UINT32(1797932467u, epoch); // 2026-12-22 09:41:07 UTC
  TEST_ASSERT_EQUAL(4, q);
  TEST_ASSERT_TRUE(modemParseCclk("\r\n+CCLK: \"26/12/22,06:41:07-12\"\r\n", &epoch, &q));
  TEST_ASSERT_EQUAL_UINT32(1797932467u, epoch);
  TEST_ASSERT_EQUAL(-12, q);
  // Nothing is touched by an answer that is no good.
  epoch = 7;
  q     = 7;
  TEST_ASSERT_FALSE(modemParseCclk("+CCLK: \"04/01/01,00:00:12+00\"", &epoch, &q)); // never set
  TEST_ASSERT_FALSE(modemParseCclk("+CCLK: \"26/13/22,10:41:07+04\"", &epoch, &q));
  TEST_ASSERT_FALSE(modemParseCclk("+CCLK: \"26/12/22,10:41:07+99\"", &epoch, &q));
  TEST_ASSERT_FALSE(modemParseCclk("+CCLK: \"26/12/22,10:41", &epoch, &q)); // cut short
  TEST_ASSERT_FALSE(modemParseCclk("+CCLK: \"26/12/22,10:41:07\"", &epoch, &q)); // no offset
  TEST_ASSERT_FALSE(modemParseCclk("ERROR", &epoch, &q));
  TEST_ASSERT_FALSE(modemParseCclk(nullptr, &epoch, &q));
  TEST_ASSERT_EQUAL_UINT32(7, epoch);
  TEST_ASSERT_EQUAL(7, q);

  TEST_ASSERT_EQUAL_UINT32(kModemClockRetryMs, modemClockNextMs(false, 4));
  TEST_ASSERT_EQUAL_UINT32(kModemClockRetryMs, modemClockNextMs(true, 0));
  TEST_ASSERT_EQUAL_UINT32(kModemClockRefreshMs, modemClockNextMs(true, 4));
}

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_goes_online_with_the_first_apn);
  RUN_TEST(test_waits_off_at_least_two_seconds_before_the_first_power_on);
  RUN_TEST(test_a_dead_modem_is_switched_off_after_45_s);
  RUN_TEST(test_no_sim);
  RUN_TEST(test_a_sim_that_asks_for_a_pin_stops_at_once_and_no_dial);
  RUN_TEST(test_refused_by_the_network_gives_up_after_a_minute);
  RUN_TEST(test_a_refusal_followed_by_a_search_is_not_the_last_word);
  RUN_TEST(test_never_registered_is_no_network_after_two_minutes);
  RUN_TEST(test_the_third_apn_works);
  RUN_TEST(test_no_apn_works);
  RUN_TEST(test_a_refused_dial_moves_on_without_waiting_75_s);
  RUN_TEST(test_the_wait_grows_and_tops_at_30_min);
  RUN_TEST(test_going_online_clears_the_wait);
  RUN_TEST(test_a_lost_link_is_dialled_again_without_a_power_cut);
  RUN_TEST(test_online_one_late_answer_does_not_drop_the_link);
  RUN_TEST(test_the_clock_wrap_does_not_stall_the_machine);
  RUN_TEST(test_parsers);
  RUN_TEST(test_what_the_display_shows);
  RUN_TEST(test_bars_from_csq);
  RUN_TEST(test_the_clock_of_the_network);
  return UNITY_END();
}
