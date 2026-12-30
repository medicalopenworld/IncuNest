// How the display orders something to the motherBoard (stage D1 of the
// display, disp_command of incunest_dc_display_logic; decisions A4 and A5 of
// the plan). Every line built is read back with hmiParseCommand() of
// incunest_dc_hmi_link, the reader of the board: it is the contract.
#include <unity.h>

#include <cmath>
#include <cstring>
#include <string>

#include "disp_command.h"
#include "hmi_link.h"
#include "protocol.h"
#include "modules/control/photo_expiry_latch.h" // photo_hmi_fields_valid

void setUp(void) {}
void tearDown(void) {}

namespace {

// A state as the board sends it with nothing running.
DispState idleState()
{
  DispState s        = {};
  s.actuation        = 0;
  s.controlMode      = 1;
  s.airSetpoint      = 33.0;
  s.skinSetpoint     = 36.5;
  s.humiditySetpoint = 60;
  s.phototherapy     = 0;
  s.skinModeEnabled  = 0;
  s.language         = 1;
  s.alarmTest        = 255;
  s.linkBars         = -1;
  s.fields           = 24;
  return s;
}

DispIntent intentOf(DispIntentKind k, int air = 0, int hum = 0, int photo = 0)
{
  DispIntent i    = {};
  i.kind          = k;
  i.air_tenths    = air;
  i.humidity_pct  = hum;
  i.photo_minutes = photo;
  return i;
}

// Builds the line and reads it back as the board does.
HmiCommand built(const DispState &s, const DispIntent &i)
{
  char line[DispCommandSender::kLineMax];
  TEST_ASSERT_EQUAL(DispBuild::Ok, dispBuildCommand(&s, 0, i, line, sizeof(line)));
  const size_t n = strlen(line);
  TEST_ASSERT_TRUE(n > 0 && line[n - 1] == '\n');
  line[n - 1] = '\0'; // the board reads lines without their end of line
  TEST_ASSERT_EQUAL_MESSAGE(HmiLine::Command, hmiClassify(line), line);
  HmiCommand c = {};
  TEST_ASSERT_TRUE_MESSAGE(hmiParseCommand(line, &c), line);
  TEST_ASSERT_TRUE(photo_hmi_fields_valid(c.phototherapyMode, c.photoMinutesRemaining));
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, c.muteAlarm, "mute is always 0");
  if (i.kind != DispIntentKind::PhototherapyOn) {
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, c.photoMinutesRemaining, "photoMin 0 unless starting");
  }
  return c;
}

// The state the board would send back after applying the command.
DispState echo(const DispState &before, const HmiCommand &c)
{
  DispState s        = before;
  s.actuation        = c.actuation & 3;
  s.controlMode      = c.controlMode;
  s.airSetpoint      = std::round(c.desiredAirTemperature * 100.0) / 100.0; // %.2f
  s.skinSetpoint     = c.desiredSkinTemperature;
  s.humiditySetpoint = std::round(c.desiredHumidity); // %.0f
  s.skinModeEnabled  = c.skinModeEnabled;
  s.phototherapy     = c.phototherapyMode;
  if (c.photoMinutesRemaining > 0) {
    s.photoTimeRemaining = (c.photoMinutesRemaining - 1) + 0.59;
  }
  return s;
}

} // namespace

// ---- No command without a fresh state (A4) ----------------------------------------

void test_no_command_without_state_or_with_a_stale_one(void)
{
  char line[96] = "untouched";
  const DispIntent i = intentOf(DispIntentKind::TemperatureOn, 330);
  TEST_ASSERT_EQUAL(DispBuild::NoState, dispBuildCommand(nullptr, 0, i, line, sizeof(line)));
  const DispState s = idleState();
  TEST_ASSERT_EQUAL(DispBuild::StaleState,
                    dispBuildCommand(&s, kDispStateMaxAgeMs + 1, i, line, sizeof(line)));
  TEST_ASSERT_EQUAL(DispBuild::Ok, dispBuildCommand(&s, kDispStateMaxAgeMs, i, line, sizeof(line)));
  char tiny[10];
  TEST_ASSERT_EQUAL(DispBuild::TooLong, dispBuildCommand(&s, 0, i, tiny, sizeof(tiny)));
  TEST_ASSERT_EQUAL(DispBuild::TooLong, dispBuildCommand(&s, 0, i, nullptr, 0));
}

// ---- Ranges and steps (A5) -----------------------------------------------------------

void test_air_range_and_step_in_tenths(void)
{
  const DispState s = idleState();
  char line[96];
  int ok = 0;
  for (int t = 250; t <= 400; ++t) {
    const bool expect = t >= 300 && t <= 370 && (t % 2) == 0;
    const DispBuild b =
        dispBuildCommand(&s, 0, intentOf(DispIntentKind::TemperatureOn, t), line, sizeof(line));
    TEST_ASSERT_EQUAL_MESSAGE(expect ? DispBuild::Ok : DispBuild::OutOfRange, b, line);
    if (expect) {
      ++ok;
      const HmiCommand c = built(s, intentOf(DispIntentKind::TemperatureOn, t));
      // Exactly the tenths asked, never a rounding of a float.
      TEST_ASSERT_EQUAL_INT(t, static_cast<int>(std::lround(c.desiredAirTemperature * 10.0)));
      TEST_ASSERT_DOUBLE_WITHIN(1e-9, t / 10.0, c.desiredAirTemperature);
    }
  }
  TEST_ASSERT_EQUAL_INT(36, ok); // 30.0, 30.2 ... 37.0
}

void test_humidity_and_photo_ranges(void)
{
  DispState s = idleState();
  char line[96];
  for (int h = 0; h <= 100; ++h) {
    const bool expect = h >= 20 && h <= 90 && (h % 5) == 0;
    TEST_ASSERT_EQUAL(expect ? DispBuild::Ok : DispBuild::OutOfRange,
                      dispBuildCommand(&s, 0, intentOf(DispIntentKind::HumidityOn, 0, h), line, sizeof(line)));
  }
  for (int m = 0; m <= 700; m += 10) {
    const bool expect = m >= 120 && m <= 600;
    TEST_ASSERT_EQUAL(expect ? DispBuild::Ok : DispBuild::OutOfRange,
                      dispBuildCommand(&s, 0, intentOf(DispIntentKind::PhototherapyOn, 0, 0, m), line,
                                       sizeof(line)));
  }
  TEST_ASSERT_EQUAL(DispBuild::Ok,
                    dispBuildCommand(&s, 0, intentOf(DispIntentKind::PhototherapyOn, 0, 0, 121), line, sizeof(line)));
  TEST_ASSERT_EQUAL(DispBuild::OutOfRange,
                    dispBuildCommand(&s, 0, intentOf(DispIntentKind::PhototherapyOn, 0, 0, 119), line, sizeof(line)));
  // Set points out of range are refused before anything else is looked at.
  s.actuation = 3;
  TEST_ASSERT_EQUAL(DispBuild::OutOfRange,
                    dispBuildCommand(&s, 0, intentOf(DispIntentKind::AirSetpoint, 371), line, sizeof(line)));
  TEST_ASSERT_EQUAL(DispBuild::OutOfRange,
                    dispBuildCommand(&s, 0, intentOf(DispIntentKind::HumiditySetpoint, 0, 92), line, sizeof(line)));
}

void test_setpoint_for_a_control_that_is_off_is_not_running(void)
{
  DispState s = idleState();
  char line[96];
  TEST_ASSERT_EQUAL(DispBuild::NotRunning,
                    dispBuildCommand(&s, 0, intentOf(DispIntentKind::AirSetpoint, 340), line, sizeof(line)));
  TEST_ASSERT_EQUAL(DispBuild::NotRunning,
                    dispBuildCommand(&s, 0, intentOf(DispIntentKind::HumiditySetpoint, 0, 50), line, sizeof(line)));
  // Humidity on, temperature off: still no air set point.
  s.actuation = 2;
  TEST_ASSERT_EQUAL(DispBuild::NotRunning,
                    dispBuildCommand(&s, 0, intentOf(DispIntentKind::AirSetpoint, 340), line, sizeof(line)));
  TEST_ASSERT_EQUAL(DispBuild::Ok,
                    dispBuildCommand(&s, 0, intentOf(DispIntentKind::HumiditySetpoint, 0, 50), line, sizeof(line)));
  // Temperature on in skin mode: the air set point is not the one regulated.
  s.actuation   = 1;
  s.controlMode = 0;
  TEST_ASSERT_EQUAL(DispBuild::NotRunning,
                    dispBuildCommand(&s, 0, intentOf(DispIntentKind::AirSetpoint, 340), line, sizeof(line)));
  s.controlMode = 1;
  TEST_ASSERT_EQUAL(DispBuild::Ok,
                    dispBuildCommand(&s, 0, intentOf(DispIntentKind::AirSetpoint, 340), line, sizeof(line)));
}

// ---- What each line orders ------------------------------------------------------------

void test_actuation_composition(void)
{
  DispState s = idleState();
  // 0 -> temperature (1), -> and humidity (3), -> temperature off (2), -> off (0).
  HmiCommand c = built(s, intentOf(DispIntentKind::TemperatureOn, 334));
  TEST_ASSERT_EQUAL_INT(1, c.actuation);
  TEST_ASSERT_EQUAL_INT(1, c.controlMode);
  s = echo(s, c);
  c = built(s, intentOf(DispIntentKind::HumidityOn, 0, 65));
  TEST_ASSERT_EQUAL_INT(3, c.actuation);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 33.4, c.desiredAirTemperature); // kept
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 65.0, c.desiredHumidity);
  s = echo(s, c);
  c = built(s, intentOf(DispIntentKind::TemperatureOff));
  TEST_ASSERT_EQUAL_INT(2, c.actuation);
  s = echo(s, c);
  c = built(s, intentOf(DispIntentKind::HumidityOff));
  TEST_ASSERT_EQUAL_INT(0, c.actuation);
  // Humidity alone, then temperature on top of it.
  s = echo(s, built(s, intentOf(DispIntentKind::HumidityOn, 0, 40)));
  TEST_ASSERT_EQUAL_INT(2, s.actuation);
  c = built(s, intentOf(DispIntentKind::TemperatureOn, 300));
  TEST_ASSERT_EQUAL_INT(3, c.actuation);
}

void test_temperature_on_sets_air_mode(void)
{
  DispState s   = idleState();
  s.controlMode = 0; // the board was left in skin mode
  s.skinModeEnabled = 1;
  const HmiCommand c = built(s, intentOf(DispIntentKind::TemperatureOn, 350));
  TEST_ASSERT_EQUAL_INT(1, c.controlMode);
  TEST_ASSERT_EQUAL_INT(1, c.skinModeEnabled); // not touched by the intent
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 35.0, c.desiredAirTemperature);
}

void test_untouched_fields_keep_the_board_values(void)
{
  DispState s          = idleState();
  s.actuation          = 3;
  s.controlMode        = 1;
  s.airSetpoint        = 34.6;
  s.skinSetpoint       = 36.25;
  s.humiditySetpoint   = 70;
  s.phototherapy       = 1;
  s.photoTimeRemaining = 87.12;
  s.skinModeEnabled    = 1;
  s.language           = 3;

  const DispIntentKind kinds[] = {DispIntentKind::AirSetpoint, DispIntentKind::HumiditySetpoint,
                                  DispIntentKind::TemperatureOff, DispIntentKind::HumidityOff,
                                  DispIntentKind::PhototherapyOff, DispIntentKind::PhototherapyOn};
  for (DispIntentKind k : kinds) {
    const DispIntent i = intentOf(k, 348, 75, 240);
    const HmiCommand c = built(s, i);
    TEST_ASSERT_EQUAL_INT(1, c.skinModeEnabled);
    TEST_ASSERT_EQUAL_INT(1, c.controlMode);
    TEST_ASSERT_EQUAL_INT(3, c.language);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, 36.25, c.desiredSkinTemperature);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, k == DispIntentKind::AirSetpoint ? 34.8 : 34.6,
                              c.desiredAirTemperature);
    TEST_ASSERT_DOUBLE_WITHIN(1e-9, k == DispIntentKind::HumiditySetpoint ? 75.0 : 70.0,
                              c.desiredHumidity);
    const int act = k == DispIntentKind::TemperatureOff ? 2 : k == DispIntentKind::HumidityOff ? 1 : 3;
    TEST_ASSERT_EQUAL_INT(act, c.actuation);
    // The lamp keeps its order; photoMin is 0 unless the session starts, and
    // a running timer is then left alone by the board.
    TEST_ASSERT_EQUAL_INT(k == DispIntentKind::PhototherapyOff ? 0 : 1, c.phototherapyMode);
    TEST_ASSERT_EQUAL_INT(k == DispIntentKind::PhototherapyOn ? 240 : 0, c.photoMinutesRemaining);
  }
}

// --- Stage D5: skin mode -------------------------------------------------------

DispBuild buildOnly(const DispState &s, const DispIntent &i)
{
  char line[DispCommandSender::kLineMax];
  return dispBuildCommand(&s, 0, i, line, sizeof(line));
}

void test_temperature_on_by_skin_needs_a_valid_probe(void)
{
  DispState s      = idleState();
  s.skinSetpoint   = 37.0; // what another display left
  s.skinProbeState = SKIN_PROBE_NOT_CONNECTED;
  TEST_ASSERT_EQUAL(DispBuild::NoProbe, buildOnly(s, intentOf(DispIntentKind::TemperatureOnSkin)));
  s.skinProbeState = SKIN_PROBE_VALID;
  const HmiCommand c = built(s, intentOf(DispIntentKind::TemperatureOnSkin));
  TEST_ASSERT_EQUAL_INT(1, c.actuation);
  TEST_ASSERT_EQUAL_INT(0, c.controlMode);
  TEST_ASSERT_EQUAL_INT(1, c.skinModeEnabled);
  // Always the fixed set point, whatever the board held (36.5: inside the 35
  // to 37.5 of IEC 60601-2-19 201.15.4.2.2.102).
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 36.5, c.desiredSkinTemperature);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 33.0, c.desiredAirTemperature); // untouched
}

void test_mode_changes_while_the_temperature_runs(void)
{
  DispState s      = idleState();
  s.skinProbeState = SKIN_PROBE_VALID;
  s.skinSetpoint   = 37.0;
  // Off: there is no mode to change.
  TEST_ASSERT_EQUAL(DispBuild::NotRunning, buildOnly(s, intentOf(DispIntentKind::ModeSkin)));
  TEST_ASSERT_EQUAL(DispBuild::NotRunning, buildOnly(s, intentOf(DispIntentKind::ModeAir, 340)));
  s.actuation = 3;
  // Running by air, the switch of the skin mode off: refused.
  TEST_ASSERT_EQUAL(DispBuild::NotEnabled, buildOnly(s, intentOf(DispIntentKind::ModeSkin)));
  s.skinModeEnabled = 1;
  s.skinProbeState  = SKIN_PROBE_NOT_CONNECTED;
  TEST_ASSERT_EQUAL(DispBuild::NoProbe, buildOnly(s, intentOf(DispIntentKind::ModeSkin)));
  s.skinProbeState = SKIN_PROBE_VALID;
  HmiCommand c     = built(s, intentOf(DispIntentKind::ModeSkin));
  TEST_ASSERT_EQUAL_INT(3, c.actuation); // the humidity goes on
  TEST_ASSERT_EQUAL_INT(0, c.controlMode);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 36.5, c.desiredSkinTemperature);

  // Back to air: needs no probe, and a set point on the grid.
  s.controlMode    = 0;
  s.skinProbeState = SKIN_PROBE_NOT_CONNECTED;
  TEST_ASSERT_EQUAL(DispBuild::OutOfRange, buildOnly(s, intentOf(DispIntentKind::ModeAir, 341)));
  TEST_ASSERT_EQUAL(DispBuild::OutOfRange, buildOnly(s, intentOf(DispIntentKind::ModeAir, 372)));
  c = built(s, intentOf(DispIntentKind::ModeAir, 342));
  TEST_ASSERT_EQUAL_INT(1, c.controlMode);
  TEST_ASSERT_EQUAL_INT(3, c.actuation);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 34.2, c.desiredAirTemperature);
  TEST_ASSERT_EQUAL_INT(1, c.skinModeEnabled);
  // The air set point is still not changed while the skin rules.
  TEST_ASSERT_EQUAL(DispBuild::NotRunning, buildOnly(s, intentOf(DispIntentKind::AirSetpoint, 342)));
}

void test_the_skin_mode_switch(void)
{
  DispState s = idleState();
  TEST_ASSERT_EQUAL(DispBuild::NoProbe, buildOnly(s, intentOf(DispIntentKind::SkinEnable)));
  s.skinProbeState = SKIN_PROBE_VALID;
  HmiCommand c     = built(s, intentOf(DispIntentKind::SkinEnable));
  TEST_ASSERT_EQUAL_INT(1, c.skinModeEnabled);
  TEST_ASSERT_EQUAL_INT(0, c.actuation); // switches nothing on
  TEST_ASSERT_EQUAL_INT(1, c.controlMode);

  // Off with nothing running, or running by air: only the switch changes.
  s.skinModeEnabled = 1;
  s.actuation       = 1;
  c = built(s, intentOf(DispIntentKind::SkinDisable, 0));
  TEST_ASSERT_EQUAL_INT(0, c.skinModeEnabled);
  TEST_ASSERT_EQUAL_INT(1, c.controlMode);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 33.0, c.desiredAirTemperature);
  // Off while the skin rules: the control goes on by air with the set point
  // given, and is never left regulating by a mode that is switched off.
  s.controlMode = 0;
  TEST_ASSERT_EQUAL(DispBuild::OutOfRange, buildOnly(s, intentOf(DispIntentKind::SkinDisable, 0)));
  c = built(s, intentOf(DispIntentKind::SkinDisable, 336));
  TEST_ASSERT_EQUAL_INT(0, c.skinModeEnabled);
  TEST_ASSERT_EQUAL_INT(1, c.controlMode);
  TEST_ASSERT_EQUAL_INT(1, c.actuation);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 33.6, c.desiredAirTemperature);
}

void test_state_matches_the_skin_intents(void)
{
  DispState s       = idleState();
  s.actuation       = 1;
  s.controlMode     = 0;
  s.skinModeEnabled = 1;
  s.skinSetpoint    = 37.0;
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::TemperatureOnSkin)));
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::ModeSkin)));
  s.skinSetpoint = 36.5;
  TEST_ASSERT_TRUE(dispStateMatches(s, intentOf(DispIntentKind::TemperatureOnSkin)));
  TEST_ASSERT_TRUE(dispStateMatches(s, intentOf(DispIntentKind::ModeSkin)));
  TEST_ASSERT_TRUE(dispStateMatches(s, intentOf(DispIntentKind::SkinEnable)));
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::SkinDisable, 336)));
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::ModeAir, 330)));
  s.controlMode = 1;
  TEST_ASSERT_TRUE(dispStateMatches(s, intentOf(DispIntentKind::ModeAir, 330)));
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::ModeAir, 332)));
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::TemperatureOnSkin)));
  s.skinModeEnabled = 0;
  TEST_ASSERT_TRUE(dispStateMatches(s, intentOf(DispIntentKind::SkinDisable, 336)));
  s.actuation = 0;
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::ModeSkin)));
}

void test_state_matches(void)
{
  DispState s = idleState();
  TEST_ASSERT_TRUE(dispStateMatches(s, intentOf(DispIntentKind::TemperatureOff)));
  TEST_ASSERT_TRUE(dispStateMatches(s, intentOf(DispIntentKind::HumidityOff)));
  TEST_ASSERT_TRUE(dispStateMatches(s, intentOf(DispIntentKind::PhototherapyOff)));
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::TemperatureOn, 330)));

  // Every intent matches the echo of its own line, and not the state before.
  const DispIntent intents[] = {
      intentOf(DispIntentKind::TemperatureOn, 368), intentOf(DispIntentKind::HumidityOn, 0, 85),
      intentOf(DispIntentKind::PhototherapyOn, 0, 0, 600)};
  for (const DispIntent &i : intents) {
    TEST_ASSERT_FALSE(dispStateMatches(s, i));
    TEST_ASSERT_TRUE(dispStateMatches(echo(s, built(s, i)), i));
  }
  // Set points compared in tenths as the board echoes them (%.2f).
  s.actuation   = 1;
  s.airSetpoint = 33.20;
  TEST_ASSERT_TRUE(dispStateMatches(s, intentOf(DispIntentKind::AirSetpoint, 332)));
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::AirSetpoint, 334)));
  s.controlMode = 0;
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::TemperatureOn, 332)));
  // A phototherapy session of very different length does not count.
  s.phototherapy       = 1;
  s.photoTimeRemaining = 300.10;
  TEST_ASSERT_FALSE(dispStateMatches(s, intentOf(DispIntentKind::PhototherapyOn, 0, 0, 120)));
  s.photoTimeRemaining = 119.59;
  TEST_ASSERT_TRUE(dispStateMatches(s, intentOf(DispIntentKind::PhototherapyOn, 0, 0, 120)));
}

// ---- The sender ---------------------------------------------------------------------

void test_sender_repeats_until_confirmed(void)
{
  DispCommandSender tx;
  DispState s = idleState();
  const DispIntent i = intentOf(DispIntentKind::TemperatureOn, 330);
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(i, &s, 100, 1000));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx.status());

  const char *l = tx.poll(&s, 100, 1000);
  TEST_ASSERT_NOT_NULL(l);
  std::string first(l);
  TEST_ASSERT_NULL(tx.poll(&s, 300, 1500)); // not before kRepeatMs
  TEST_ASSERT_NULL(tx.poll(&s, 900, 1999));
  l = tx.poll(&s, 0, 2000);
  TEST_ASSERT_NOT_NULL(l);
  TEST_ASSERT_EQUAL_STRING(first.c_str(), l);

  // The board changed the humidity meanwhile: the repeat is rebuilt on it.
  s.actuation        = 2;
  s.humiditySetpoint = 45;
  l = tx.poll(&s, 0, 3000);
  TEST_ASSERT_NOT_NULL(l);
  std::string again(l);
  again.pop_back();
  HmiCommand c = {};
  TEST_ASSERT_TRUE(hmiParseCommand(again.c_str(), &c));
  TEST_ASSERT_EQUAL_INT(3, c.actuation);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 45.0, c.desiredHumidity);

  // The state reports it: Confirmed, nothing more is sent.
  s = echo(s, c);
  TEST_ASSERT_NULL(tx.poll(&s, 0, 3500));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Confirmed, tx.status());
  TEST_ASSERT_NULL(tx.poll(&s, 0, 9000));
  tx.acknowledge();
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Idle, tx.status());
}

void test_sender_fails_after_give_up(void)
{
  DispCommandSender tx;
  const DispState s = idleState();
  const DispIntent i = intentOf(DispIntentKind::HumidityOn, 0, 50);
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(i, &s, 0, 0));
  int sent = 0;
  for (uint32_t t = 0; t < DispCommandSender::kGiveUpMs; t += 100) {
    if (tx.poll(&s, 0, t) != nullptr) {
      ++sent;
    }
  }
  TEST_ASSERT_EQUAL_INT(10, sent); // at 0, 1000 ... 9000
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx.status());
  TEST_ASSERT_NULL(tx.poll(&s, 0, DispCommandSender::kGiveUpMs));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Failed, tx.status());
  TEST_ASSERT_NULL(tx.poll(&s, 0, DispCommandSender::kGiveUpMs + 1000));
  tx.acknowledge();
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Idle, tx.status());
}

void test_sender_sends_nothing_while_stale(void)
{
  DispCommandSender tx;
  const DispState s = idleState();
  const DispIntent i = intentOf(DispIntentKind::PhototherapyOn, 0, 0, 120);
  // submit refuses on a missing or stale state and leaves the sender Idle.
  TEST_ASSERT_EQUAL(DispBuild::NoState, tx.submit(i, nullptr, 0, 0));
  TEST_ASSERT_EQUAL(DispBuild::StaleState, tx.submit(i, &s, kDispStateMaxAgeMs + 1, 0));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Idle, tx.status());
  TEST_ASSERT_NULL(tx.poll(&s, 0, 0));

  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(i, &s, 0, 0));
  TEST_ASSERT_NOT_NULL(tx.poll(&s, 0, 0));
  // The state goes stale (link trouble): nothing goes out, and it is not
  // confirmed by an old state either.
  DispState on = s;
  on.phototherapy       = 1;
  on.photoTimeRemaining = 119.59;
  TEST_ASSERT_NULL(tx.poll(&on, kDispStateMaxAgeMs + 1, 1000));
  TEST_ASSERT_NULL(tx.poll(nullptr, 0, 2000));
  TEST_ASSERT_NULL(tx.poll(&s, 5000, 3000));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx.status());
  // Fresh again: sent at once.
  TEST_ASSERT_NOT_NULL(tx.poll(&s, 0, 3100));
  // Stale until the give-up: Failed.
  TEST_ASSERT_NULL(tx.poll(&s, 9999, DispCommandSender::kGiveUpMs));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Failed, tx.status());
}

void test_sender_new_submit_replaces_the_pending_one(void)
{
  DispCommandSender tx;
  DispState s = idleState();
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(intentOf(DispIntentKind::TemperatureOn, 330), &s, 0, 0));
  TEST_ASSERT_NOT_NULL(tx.poll(&s, 0, 0));
  // A refused submit leaves the pending one as it was.
  TEST_ASSERT_EQUAL(DispBuild::OutOfRange, tx.submit(intentOf(DispIntentKind::TemperatureOn, 380), &s, 0, 500));
  TEST_ASSERT_EQUAL(DispIntentKind::TemperatureOn, tx.intent().kind);
  TEST_ASSERT_EQUAL_INT(330, tx.intent().air_tenths);
  // The operator changes their mind before the echo.
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(intentOf(DispIntentKind::TemperatureOn, 340), &s, 0, 600));
  TEST_ASSERT_EQUAL_INT(340, tx.intent().air_tenths);
  const char *l = tx.poll(&s, 0, 600); // sent at once, not after kRepeatMs
  TEST_ASSERT_NOT_NULL(l);
  TEST_ASSERT_NOT_NULL(strstr(l, ",34.0,"));
  // The old order's echo does not confirm the new one.
  s.actuation   = 1;
  s.airSetpoint = 33.0;
  TEST_ASSERT_NULL(tx.poll(&s, 0, 700));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx.status());
  // The give-up counts from the new submit.
  TEST_ASSERT_NOT_NULL(tx.poll(&s, 0, 600 + DispCommandSender::kGiveUpMs - 1000));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx.status());
  s.airSetpoint = 34.0;
  TEST_ASSERT_NULL(tx.poll(&s, 0, 600 + DispCommandSender::kGiveUpMs - 1));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Confirmed, tx.status());
  // Pending is not acknowledged away.
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(intentOf(DispIntentKind::TemperatureOff), &s, 0, 20000));
  tx.acknowledge();
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx.status());
}

// TURN OFF confirmed, then a humidity arrow before the next CTRL,STATE: the
// humidity line would be built on a state that still has the temperature on
// and would switch the heater back on. Another kind of intent waits.
void test_sender_refuses_another_kind_while_one_is_pending(void)
{
  DispCommandSender tx;
  DispState s        = idleState();
  s.actuation        = 3; // temperature and humidity on
  s.humiditySetpoint = 60;
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(intentOf(DispIntentKind::TemperatureOff), &s, 0, 0));
  const char *l = tx.poll(&s, 0, 0);
  TEST_ASSERT_NOT_NULL(l);
  std::string off(l);

  // The board has not reported the order yet: refused, the pending one stays.
  TEST_ASSERT_EQUAL(DispBuild::Busy,
                    tx.submit(intentOf(DispIntentKind::HumiditySetpoint, 0, 65), &s, 0, 300));
  TEST_ASSERT_EQUAL(DispBuild::Busy,
                    tx.submit(intentOf(DispIntentKind::PhototherapyOn, 0, 0, 60), &s, 0, 300));
  TEST_ASSERT_EQUAL(DispBuild::Busy,
                    tx.submit(intentOf(DispIntentKind::AirSetpoint, 340), &s, 0, 300));
  TEST_ASSERT_EQUAL(DispIntentKind::TemperatureOff, tx.intent().kind);
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx.status());
  // The same kind is not refused (a second touch on TURN OFF).
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(intentOf(DispIntentKind::TemperatureOff), &s, 0, 400));
  l = tx.poll(&s, 0, 400);
  TEST_ASSERT_NOT_NULL(l);
  TEST_ASSERT_EQUAL_STRING(off.c_str(), l);

  // Reported: the humidity order now goes out on a state without the heater.
  s.actuation = 2;
  TEST_ASSERT_NULL(tx.poll(&s, 0, 1000));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Confirmed, tx.status());
  TEST_ASSERT_EQUAL(DispBuild::Ok,
                    tx.submit(intentOf(DispIntentKind::HumiditySetpoint, 0, 65), &s, 0, 1100));
  l = tx.poll(&s, 0, 1100);
  TEST_ASSERT_NOT_NULL(l);
  std::string hum(l);
  hum.pop_back();
  HmiCommand c = {};
  TEST_ASSERT_TRUE(hmiParseCommand(hum.c_str(), &c));
  TEST_ASSERT_EQUAL_INT(2, c.actuation);

  // After a Failed one, another kind is taken again.
  DispCommandSender tx2;
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx2.submit(intentOf(DispIntentKind::TemperatureOff), &s, 0, 0));
  s.actuation = 3;
  TEST_ASSERT_NOT_NULL(tx2.poll(&s, 0, 0));
  TEST_ASSERT_NULL(tx2.poll(&s, 0, DispCommandSender::kGiveUpMs));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Failed, tx2.status());
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx2.submit(intentOf(DispIntentKind::HumidityOff), &s, 0,
                                              DispCommandSender::kGiveUpMs + 100));
}

// Finding PRB-135: an order to switch off is never refused, and it never undoes
// the order that is pending.
void test_sender_always_takes_an_order_to_switch_off(void)
{
  DispCommandSender tx;
  DispState s        = idleState();
  s.actuation        = 3; // temperature and humidity on
  s.phototherapy     = 1;
  s.humiditySetpoint = 60;
  HmiCommand c       = {};
  // A macro, so that a failure names the line of the step.
#define SENT(expr)                                         \
  do {                                                     \
    const char *l_ = (expr);                               \
    TEST_ASSERT_NOT_NULL(l_);                              \
    std::string t_(l_);                                    \
    t_.pop_back();                                         \
    c = {};                                                \
    TEST_ASSERT_TRUE(hmiParseCommand(t_.c_str(), &c));     \
  } while (0)

  // TURN OFF of the temperature in flight, the state still shows it on.
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(intentOf(DispIntentKind::TemperatureOff), &s, 0, 0));
  SENT(tx.poll(&s, 0, 0));
  TEST_ASSERT_EQUAL_INT(2, c.actuation);
  // The lamp is switched off before the board reports: taken, and the line
  // keeps the temperature off (alone on this state it would switch the
  // heater back on).
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(intentOf(DispIntentKind::PhototherapyOff), &s, 0, 300));
  TEST_ASSERT_EQUAL(DispIntentKind::TemperatureOff, tx.intent().kind);
  TEST_ASSERT_EQUAL_UINT(kDispAlsoOffPhototherapy, tx.alsoOff());
  SENT(tx.poll(&s, 0, 300)); // at once, not a second later
  TEST_ASSERT_EQUAL_INT(2, c.actuation);
  TEST_ASSERT_EQUAL_INT(0, c.phototherapyMode);
  // And the humidity: the three are off in one line.
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(intentOf(DispIntentKind::HumidityOff), &s, 0, 400));
  SENT(tx.poll(&s, 0, 400));
  TEST_ASSERT_EQUAL_INT(0, c.actuation);
  TEST_ASSERT_EQUAL_INT(0, c.phototherapyMode);
  // Not confirmed until the board reports them all.
  s.actuation = 0;
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx.status());
  SENT(tx.poll(&s, 0, 1500));
  s.phototherapy = 0;
  TEST_ASSERT_NULL(tx.poll(&s, 0, 1600));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Confirmed, tx.status());
  tx.acknowledge();
  TEST_ASSERT_EQUAL_UINT(0, tx.alsoOff());

  // An order to switch on that the board does not confirm: the order to
  // switch that therapy off takes its place.
  DispCommandSender tx2;
  s = idleState();
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx2.submit(intentOf(DispIntentKind::TemperatureOn, 340), &s, 0, 0));
  SENT(tx2.poll(&s, 0, 0));
  TEST_ASSERT_EQUAL_INT(1, c.actuation);
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx2.submit(intentOf(DispIntentKind::TemperatureOff), &s, 0, 200));
  TEST_ASSERT_EQUAL(DispIntentKind::TemperatureOff, tx2.intent().kind);
  TEST_ASSERT_EQUAL_UINT(0, tx2.alsoOff());
  // The state still says "off" because the board has not reported the order
  // to switch on: it confirms nothing, the line goes out.
  SENT(tx2.poll(&s, 0, 200));
  TEST_ASSERT_EQUAL_INT(0, c.actuation);
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx2.status());
  // Nor does that same old state, 150 ms later (received 250 ms ago).
  TEST_ASSERT_NULL(tx2.poll(&s, 250, 350));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx2.status());
  // A state received after the line went out does.
  TEST_ASSERT_NULL(tx2.poll(&s, 50, 400));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Confirmed, tx2.status());

  // The same with a set point that replaces one already sent: the old state
  // shows the new value only because the board has not reported the first.
  DispCommandSender tx2b;
  s             = idleState();
  s.actuation   = 1;
  s.airSetpoint = 33.0;
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx2b.submit(intentOf(DispIntentKind::AirSetpoint, 340), &s, 0, 0));
  SENT(tx2b.poll(&s, 0, 0));
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx2b.submit(intentOf(DispIntentKind::AirSetpoint, 330), &s, 0, 100));
  SENT(tx2b.poll(&s, 100, 100));
  TEST_ASSERT_EQUAL_DOUBLE(33.0, c.desiredAirTemperature);
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx2b.status());
  // Never sent, the first one leaves nothing in flight: confirmed at once.
  DispCommandSender tx2c;
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx2c.submit(intentOf(DispIntentKind::AirSetpoint, 340), &s, 0, 0));
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx2c.submit(intentOf(DispIntentKind::AirSetpoint, 330), &s, 0, 10));
  TEST_ASSERT_NULL(tx2c.poll(&s, 0, 10));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Confirmed, tx2c.status());

  // An order of another therapy pending: it is kept, and the order to switch
  // off rides with it.
  DispCommandSender tx3;
  s              = idleState();
  s.phototherapy = 1;
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx3.submit(intentOf(DispIntentKind::HumidityOn, 0, 60), &s, 0, 0));
  SENT(tx3.poll(&s, 0, 0));
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx3.submit(intentOf(DispIntentKind::PhototherapyOff), &s, 0, 100));
  TEST_ASSERT_EQUAL(DispIntentKind::HumidityOn, tx3.intent().kind);
  SENT(tx3.poll(&s, 0, 100));
  TEST_ASSERT_EQUAL_INT(2, c.actuation);
  TEST_ASSERT_EQUAL_INT(0, c.phototherapyMode);
  // Anything else of another kind is still refused.
  TEST_ASSERT_EQUAL(DispBuild::Busy, tx3.submit(intentOf(DispIntentKind::TemperatureOn, 340), &s, 0, 150));

  // The pending order stops applying (the board switched the humidity off):
  // what rides with it is still sent.
  DispCommandSender tx4;
  s              = idleState();
  s.actuation    = 2;
  s.phototherapy = 1;
  TEST_ASSERT_EQUAL(DispBuild::Ok,
                    tx4.submit(intentOf(DispIntentKind::HumiditySetpoint, 0, 65), &s, 0, 0));
  SENT(tx4.poll(&s, 0, 0));
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx4.submit(intentOf(DispIntentKind::PhototherapyOff), &s, 0, 100));
  SENT(tx4.poll(&s, 0, 100));
  s.actuation = 0;
  SENT(tx4.poll(&s, 0, 1200));
  TEST_ASSERT_EQUAL(DispIntentKind::PhototherapyOff, tx4.intent().kind);
  TEST_ASSERT_EQUAL_INT(0, c.phototherapyMode);
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx4.status());
  // And submitted when the pending order has already stopped applying.
  DispCommandSender tx5;
  s              = idleState();
  s.actuation    = 2;
  s.phototherapy = 1;
  TEST_ASSERT_EQUAL(DispBuild::Ok,
                    tx5.submit(intentOf(DispIntentKind::HumiditySetpoint, 0, 65), &s, 0, 0));
  s.actuation = 0;
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx5.submit(intentOf(DispIntentKind::PhototherapyOff), &s, 0, 100));
  TEST_ASSERT_EQUAL(DispIntentKind::PhototherapyOff, tx5.intent().kind);
  SENT(tx5.poll(&s, 0, 100));
  TEST_ASSERT_EQUAL_INT(0, c.phototherapyMode);
}
#undef SENT

void test_sender_intent_that_no_longer_applies_fails(void)
{
  DispCommandSender tx;
  DispState s = idleState();
  s.actuation = 2;
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(intentOf(DispIntentKind::HumiditySetpoint, 0, 70), &s, 0, 0));
  // The board switched humidity off meanwhile (another order, an alarm cut).
  s.actuation = 0;
  TEST_ASSERT_NULL(tx.poll(&s, 0, 0));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Failed, tx.status());
}

void test_sender_across_the_wrap_of_the_counter(void)
{
  DispCommandSender tx;
  const DispState s  = idleState();
  const uint32_t t0  = 0xFFFFFC18u; // 1000 ms before the wrap
  TEST_ASSERT_EQUAL(DispBuild::Ok, tx.submit(intentOf(DispIntentKind::TemperatureOn, 330), &s, 0, t0));
  TEST_ASSERT_NOT_NULL(tx.poll(&s, 0, t0));
  TEST_ASSERT_NULL(tx.poll(&s, 0, t0 + 999));
  TEST_ASSERT_NOT_NULL(tx.poll(&s, 0, t0 + 1000)); // = 0 after the wrap
  TEST_ASSERT_NULL(tx.poll(&s, 0, t0 + 1500));
  TEST_ASSERT_NOT_NULL(tx.poll(&s, 0, t0 + 2000));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Pending, tx.status());
  TEST_ASSERT_NULL(tx.poll(&s, 0, t0 + DispCommandSender::kGiveUpMs));
  TEST_ASSERT_EQUAL(DispCommandSender::Status::Failed, tx.status());
}

// ---- The language (stage D6) ---------------------------------------------------------

void test_language_intent_changes_only_the_language(void)
{
  DispState s        = idleState();
  s.actuation        = 3;
  s.airSetpoint      = 34.6;
  s.humiditySetpoint = 70;
  s.phototherapy     = 1;
  s.skinModeEnabled  = 1;
  s.language         = 1;
  DispIntent i = intentOf(DispIntentKind::Language);
  i.language   = 2;
  const HmiCommand c = built(s, i);
  TEST_ASSERT_EQUAL_INT(2, c.language);
  TEST_ASSERT_EQUAL_INT(3, c.actuation);
  TEST_ASSERT_EQUAL_INT(1, c.phototherapyMode);
  TEST_ASSERT_EQUAL_INT(1, c.skinModeEnabled);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 34.6, c.desiredAirTemperature);
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 70.0, c.desiredHumidity);

  TEST_ASSERT_FALSE(dispStateMatches(s, i));
  s.language = 2;
  TEST_ASSERT_TRUE(dispStateMatches(s, i));

  char line[96];
  i.language = -1;
  TEST_ASSERT_EQUAL(DispBuild::OutOfRange, dispBuildCommand(&s, 0, i, line, sizeof(line)));
  i.language = 4;
  TEST_ASSERT_EQUAL(DispBuild::OutOfRange, dispBuildCommand(&s, 0, i, line, sizeof(line)));
}

void test_language_is_sent_again_when_the_board_reports_another(void)
{
  DispState s = idleState();
  s.language  = 1;
  TEST_ASSERT_FALSE(dispLanguageNeedsSync(&s, 0, 1));
  TEST_ASSERT_TRUE(dispLanguageNeedsSync(&s, 0, 0));
  TEST_ASSERT_TRUE(dispLanguageNeedsSync(&s, kDispStateMaxAgeMs, 3));
  // Never on a stale or missing state, nor for a language that is not one.
  TEST_ASSERT_FALSE(dispLanguageNeedsSync(&s, kDispStateMaxAgeMs + 1, 3));
  TEST_ASSERT_FALSE(dispLanguageNeedsSync(nullptr, 0, 3));
  TEST_ASSERT_FALSE(dispLanguageNeedsSync(&s, 0, 4));
  TEST_ASSERT_FALSE(dispLanguageNeedsSync(&s, 0, -1));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_language_intent_changes_only_the_language);
  RUN_TEST(test_language_is_sent_again_when_the_board_reports_another);
  RUN_TEST(test_no_command_without_state_or_with_a_stale_one);
  RUN_TEST(test_air_range_and_step_in_tenths);
  RUN_TEST(test_humidity_and_photo_ranges);
  RUN_TEST(test_setpoint_for_a_control_that_is_off_is_not_running);
  RUN_TEST(test_actuation_composition);
  RUN_TEST(test_temperature_on_sets_air_mode);
  RUN_TEST(test_untouched_fields_keep_the_board_values);
  RUN_TEST(test_temperature_on_by_skin_needs_a_valid_probe);
  RUN_TEST(test_mode_changes_while_the_temperature_runs);
  RUN_TEST(test_the_skin_mode_switch);
  RUN_TEST(test_state_matches_the_skin_intents);
  RUN_TEST(test_state_matches);
  RUN_TEST(test_sender_repeats_until_confirmed);
  RUN_TEST(test_sender_fails_after_give_up);
  RUN_TEST(test_sender_sends_nothing_while_stale);
  RUN_TEST(test_sender_new_submit_replaces_the_pending_one);
  RUN_TEST(test_sender_refuses_another_kind_while_one_is_pending);
  RUN_TEST(test_sender_always_takes_an_order_to_switch_off);
  RUN_TEST(test_sender_intent_that_no_longer_applies_fails);
  RUN_TEST(test_sender_across_the_wrap_of_the_counter);
  return UNITY_END();
}
