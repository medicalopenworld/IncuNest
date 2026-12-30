/*
 * How the display orders something to the motherBoard (stage D1).
 *
 * Pure logic, tested on a PC. Decision A4 of the plan of the display
 * (pantalla_dc_plan.md, approved by Alex on 2026-12-14):
 *
 *   - The board owns the state. The display never sends the command line on
 *     its own: only when the operator changes something (an intent), and
 *     never before it has a CTRL,STATE younger than kDispStateMaxAgeMs.
 *     Before the first state there is no command at all, so a display that
 *     restarts cannot switch a running therapy off ("HMI,0,0,0,...", the
 *     risk of the current display at start-up), and an old echo cannot switch
 *     on what was just switched off (finding M-3 of the review of PR #62).
 *   - The line is built on the last state, changing only what the intent
 *     touches, and is sent again every kRepeatMs, rebuilt on the newest
 *     state, until the state reports what was asked (Confirmed) or kGiveUpMs
 *     pass (Failed, which the screen shows).
 *   - mute is always 0: the audio is paused alarm by alarm with
 *     HMI,ALM_SILENCE. photoMin is 0 on a line that does not start the
 *     phototherapy: with a timer running the board ignores photo=1 with 0
 *     minutes (phototherapy_timer.h of incunest_dc_control).
 *
 * The heartbeat of the display is not a command: HMI,HB,<n> (any line of the
 * display counts as its heartbeat on the board).
 *
 * Line written, as hmiParseCommand() of incunest_dc_hmi_link reads it:
 *   HMI,<act>,<skinE>,<mode>,<air>,<skin>,<hum>,<photo>,0,<lang>,<photoMin>\n
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "disp_board_state.h"

enum class DispIntentKind : uint8_t {
  TemperatureOn,    // air mode with air_tenths as set point
  TemperatureOff,
  AirSetpoint,      // new air set point; only with the temperature control on
  HumidityOn,       // with humidity_pct as set point
  HumidityOff,
  HumiditySetpoint, // only with the humidity control on
  PhototherapyOn,   // a session of photo_minutes
  PhototherapyOff,
  // Stage D5, skin mode. The skin set point is always kDispSkinFixedTenths.
  TemperatureOnSkin, // temperature on, regulated by the skin probe
  ModeAir,           // running: regulate by air, with air_tenths as set point
  ModeSkin,          // running: regulate by the skin probe
  SkinEnable,        // the SKIN MODE switch of the settings
  SkinDisable,       // and off; regulating by skin, back to air with air_tenths
  // Stage D6. The language belongs to the display (its NVS); the board holds
  // the copy it writes the alarm texts with, and loses it when it restarts.
  Language,          // the board adopts `language`
};

struct DispIntent {
  DispIntentKind kind;
  int air_tenths;    // tenths of a degree C: TemperatureOn, AirSetpoint, ModeAir, SkinDisable
  int humidity_pct;  // for HumidityOn and HumiditySetpoint
  int photo_minutes; // for PhototherapyOn
  int language;      // for Language: 0..NUM_LANGUAGES-1 of control_types.h
};

// Ranges an operator may set in stages D1 to D9 (decision A5 of the plan:
// air from 30.0 to 37.0 degrees C, nothing above 37 until the board has a
// second independent cutout, IEC 60601-2-19 201.15.4.2.2.101). The skin set
// point is fixed (decision A5): 36.5 degrees C, within the 35 to 37.5 of
// IEC 60601-2-19 201.15.4.2.2.102, and the operator cannot change it.
constexpr int kDispAirMinTenths    = 300;
constexpr int kDispAirMaxTenths    = 370;
constexpr int kDispAirStepTenths   = 2;
constexpr int kDispSkinFixedTenths = 365;
constexpr int kDispHumMinPct       = 20;
constexpr int kDispHumMaxPct       = 90;
constexpr int kDispHumStepPct      = 5;
constexpr int kDispPhotoMinMinutes = 120;
constexpr int kDispPhotoMaxMinutes = 600;

// A state older than this is not a base for a command.
constexpr uint32_t kDispStateMaxAgeMs = 2000;

enum class DispBuild : uint8_t {
  Ok,
  NoState,     // no CTRL,STATE yet
  StaleState,  // the last one is older than kDispStateMaxAgeMs
  OutOfRange,  // a value outside the ranges above, or off its step
  NotRunning,  // a set point or a mode for a control that is off
  NoProbe,     // skin mode without a valid skin probe (IEC 60601-2-19 201.12.3.102)
  NotEnabled,  // skin mode with its switch off
  TooLong,     // does not fit in the buffer
  Busy,        // another kind of intent is still pending (DispCommandSender)
};

// Stage D6: true when the board reports a language that is not the one of the
// display, so the display sends it again (the board keeps it in RAM and comes
// back in its default after a restart; the current display covers that with
// its line every second, which this one does not have). Never without a
// fresh state, nor for a language of the display that is not valid.
bool dispLanguageNeedsSync(const DispState *state, uint32_t state_age_ms, int own_language);

// Therapies to switch off on top of an intent (finding PRB-135), as bits.
inline constexpr unsigned kDispAlsoOffTemperature  = 1u << 0;
inline constexpr unsigned kDispAlsoOffHumidity     = 1u << 1;
inline constexpr unsigned kDispAlsoOffPhototherapy = 1u << 2;

// Builds the command line for one intent on the given state. state may be
// null (NoState). Returns Ok and the line in out, NUL-terminated, with '\n'.
// also_off: therapies the line switches off whatever the state and the
// intent say (kDispAlsoOff*).
DispBuild dispBuildCommand(const DispState *state, uint32_t state_age_ms, const DispIntent &intent,
                           char *out, size_t len, unsigned also_off = 0);

// true when the state already reports what the intent asked.
bool dispStateMatches(const DispState &state, const DispIntent &intent);

// One intent at a time. A new intent of the same kind replaces the one
// pending; one of another kind is refused (Busy) until the pending one is
// Confirmed or Failed. Every line carries every field, built on the last
// state: until the board reports the pending order, that state predates it,
// and a line of another kind built on it would undo the order already sent
// (TURN OFF confirmed, then a humidity arrow within the second before the
// next CTRL,STATE: the humidity line would carry act with the temperature
// still on and switch the heater back on, without the confirmation of
// decision A6). A line of the same kind sets the same field itself, so it
// cannot undo the one it replaces.
//
// An order to switch a therapy off is never refused (finding PRB-135: while the
// board did not confirm an order, up to kGiveUpMs, nothing else could be
// switched off). It does not go out alone on the old state, which could undo
// the pending order (and switch back on what a pending TURN OFF had just
// switched off): it rides with the pending one, in the same line, and both
// are confirmed together. If the pending order is about the very therapy
// being switched off, the order to switch off takes its place.
//
// An order that follows one already sent (it replaces it, or rides with it)
// is confirmed only by a state received after its own line went out: the
// state at hand may predate the order in flight, and match the new one only
// because the board has not carried out the old one yet (TURN ON sent, TURN
// OFF touched before the board reports: the old state says "off").
class DispCommandSender {
 public:
  static constexpr uint32_t kRepeatMs = 1000;
  static constexpr uint32_t kGiveUpMs = 10000;
  static constexpr size_t kLineMax    = 96;

  enum class Status : uint8_t { Idle, Pending, Confirmed, Failed };

  // Starts sending an intent. Anything but Ok leaves the sender as it was;
  // Busy while an intent of another kind is pending, unless the new one
  // switches a therapy off.
  DispBuild submit(const DispIntent &intent, const DispState *state, uint32_t state_age_ms,
                   uint32_t now_ms);

  // Call on every loop of the link task with the newest state. Returns the
  // line to send now, or nullptr. A pending intent that the state matches
  // becomes Confirmed; one that is not matched within kGiveUpMs becomes
  // Failed; while the state is missing or stale nothing is sent.
  const char *poll(const DispState *state, uint32_t state_age_ms, uint32_t now_ms);

  Status status() const { return status_; }
  const DispIntent &intent() const { return intent_; }
  // Therapies being switched off together with intent() (kDispAlsoOff*).
  unsigned alsoOff() const { return also_off_; }

  // The screen has shown Confirmed or Failed: back to Idle.
  void acknowledge();

 private:
  Status status_       = Status::Idle;
  DispIntent intent_   = {};
  unsigned also_off_   = 0;
  uint32_t started_ms_ = 0;
  uint32_t sent_ms_    = 0;
  bool sent_once_      = false;
  bool after_sent_     = false; // follows an order that had already been sent
  char line_[kLineMax] = {};
};
