#include "disp_command.h"

#include <cmath>
#include <cstdio>

#include "control_types.h" // NUM_LANGUAGES
#include "protocol.h"      // SKIN_PROBE_VALID

namespace {

// Bits of the actuation field (actuation::k* of hmi_link.h): bit 0 the
// temperature control, bit 1 the humidity control; 3 is both.
constexpr int kActTemperature = 1;
constexpr int kActHumidity    = 2;
// controlMode of the command line: 1 air, 0 skin (hmi_link.cpp).
constexpr int kModeAir  = 1;
constexpr int kModeSkin = 0;

bool airInRange(int tenths)
{
  return tenths >= kDispAirMinTenths && tenths <= kDispAirMaxTenths &&
         (tenths - kDispAirMinTenths) % kDispAirStepTenths == 0;
}

bool humInRange(int pct)
{
  return pct >= kDispHumMinPct && pct <= kDispHumMaxPct && (pct - kDispHumMinPct) % kDispHumStepPct == 0;
}

bool photoInRange(int minutes)
{
  return minutes >= kDispPhotoMinMinutes && minutes <= kDispPhotoMaxMinutes;
}

// The set points travel as the board echoes them (%.2f and %.0f); the display
// compares in integer tenths and whole percent, never two doubles.
int toTenths(double v)
{
  return static_cast<int>(std::lround(v * 10.0));
}

int toPct(double v)
{
  return static_cast<int>(std::lround(v));
}

bool tempOn(const DispState &s)
{
  return (s.actuation & kActTemperature) != 0;
}

bool humOn(const DispState &s)
{
  return (s.actuation & kActHumidity) != 0;
}

// The board regulates by the skin probe only with a valid one: without it the
// order would end in the alarm of the skin sensor and the heater cut
// (IEC 60601-2-19 201.12.3.102), so it is not sent at all.
bool probeValid(const DispState &s)
{
  return s.skinProbeState == SKIN_PROBE_VALID;
}

bool langValid(int language)
{
  return language >= 0 && language < NUM_LANGUAGES;
}

bool skinFixed(const DispState &s)
{
  return toTenths(s.skinSetpoint) == kDispSkinFixedTenths;
}

// Signed difference of two millisecond counters: right across the wrap of
// uint32_t as long as they are less than 24.8 days apart.
int32_t since(uint32_t now_ms, uint32_t then_ms)
{
  return static_cast<int32_t>(now_ms - then_ms);
}

// The therapy an order to switch off is about, as a kDispAlsoOff* bit; 0 for
// any other kind.
unsigned offBit(DispIntentKind k)
{
  switch (k) {
  case DispIntentKind::TemperatureOff:
    return kDispAlsoOffTemperature;
  case DispIntentKind::HumidityOff:
    return kDispAlsoOffHumidity;
  case DispIntentKind::PhototherapyOff:
    return kDispAlsoOffPhototherapy;
  default:
    return 0;
  }
}

// The therapy an intent is about: one that the state can only match with
// that therapy on, or its order to switch off. 0 for the rest.
unsigned therapyOf(DispIntentKind k)
{
  switch (k) {
  case DispIntentKind::TemperatureOn:
  case DispIntentKind::AirSetpoint:
  case DispIntentKind::TemperatureOnSkin:
  case DispIntentKind::ModeAir:
  case DispIntentKind::ModeSkin:
    return kDispAlsoOffTemperature;
  case DispIntentKind::HumidityOn:
  case DispIntentKind::HumiditySetpoint:
    return kDispAlsoOffHumidity;
  case DispIntentKind::PhototherapyOn:
    return kDispAlsoOffPhototherapy;
  default:
    return offBit(k);
  }
}

bool offsMatch(const DispState &s, unsigned also_off)
{
  return ((also_off & kDispAlsoOffTemperature) == 0 || !tempOn(s)) &&
         ((also_off & kDispAlsoOffHumidity) == 0 || !humOn(s)) &&
         ((also_off & kDispAlsoOffPhototherapy) == 0 || s.phototherapy == 0);
}

// The order to switch off the first therapy of a set of kDispAlsoOff* bits.
DispIntent offIntent(unsigned also_off, unsigned *bit)
{
  DispIntent i = {};
  if ((also_off & kDispAlsoOffTemperature) != 0) {
    i.kind = DispIntentKind::TemperatureOff;
    *bit   = kDispAlsoOffTemperature;
  } else if ((also_off & kDispAlsoOffHumidity) != 0) {
    i.kind = DispIntentKind::HumidityOff;
    *bit   = kDispAlsoOffHumidity;
  } else {
    i.kind = DispIntentKind::PhototherapyOff;
    *bit   = kDispAlsoOffPhototherapy;
  }
  return i;
}

} // namespace

bool dispLanguageNeedsSync(const DispState *state, uint32_t state_age_ms, int own_language)
{
  return state != nullptr && state_age_ms <= kDispStateMaxAgeMs && langValid(own_language) &&
         state->language != own_language;
}

DispBuild dispBuildCommand(const DispState *state, uint32_t state_age_ms, const DispIntent &intent,
                           char *out, size_t len, unsigned also_off)
{
  // A4: no command without a fresh state to build it on. Before the first
  // CTRL,STATE the display does not know what runs, and a line built on its
  // own defaults would switch a running therapy off (the start-up of the
  // current display, IEC 60601-2-19 201.11.8: the board resumes the therapy
  // after a supply interruption, and the display must not undo that).
  if (state == nullptr) {
    return DispBuild::NoState;
  }
  if (state_age_ms > kDispStateMaxAgeMs) {
    return DispBuild::StaleState;
  }
  const DispState &s = *state;

  // Every field starts as the board holds it; only what the intent touches
  // changes (A4: the board owns the state).
  int act       = s.actuation & (kActTemperature | kActHumidity);
  int mode      = s.controlMode;
  int skin_en   = s.skinModeEnabled != 0 ? 1 : 0;
  bool set_skin = false;
  int photo     = s.phototherapy != 0 ? 1 : 0;
  // photoMin 0 on a line that does not start the phototherapy: with a timer
  // running the board leaves it alone (phototherapy_timer.h).
  int photo_min = 0;
  bool set_air  = false;
  bool set_hum  = false;
  int air_tenths = 0;
  int hum_pct    = 0;
  int language   = s.language;

  switch (intent.kind) {
  case DispIntentKind::TemperatureOn:
    // A5: 30.0..37.0 degrees C in steps of 0.2, nothing above 37 until the
    // board has a second independent cutout (IEC 60601-2-19
    // 201.15.4.2.2.101). Air mode only in stage D1.
    if (!airInRange(intent.air_tenths)) {
      return DispBuild::OutOfRange;
    }
    act |= kActTemperature;
    mode       = kModeAir;
    set_air    = true;
    air_tenths = intent.air_tenths;
    break;
  case DispIntentKind::TemperatureOff:
    act &= ~kActTemperature;
    break;
  case DispIntentKind::AirSetpoint:
    if (!airInRange(intent.air_tenths)) {
      return DispBuild::OutOfRange;
    }
    // Only while the board runs the air control: in skin mode the air set
    // point is not the one regulated, and changing it there would show the
    // operator a set point that does nothing.
    if (!tempOn(s) || s.controlMode != kModeAir) {
      return DispBuild::NotRunning;
    }
    set_air    = true;
    air_tenths = intent.air_tenths;
    break;
  case DispIntentKind::HumidityOn:
    if (!humInRange(intent.humidity_pct)) {
      return DispBuild::OutOfRange;
    }
    act |= kActHumidity;
    set_hum = true;
    hum_pct = intent.humidity_pct;
    break;
  case DispIntentKind::HumidityOff:
    act &= ~kActHumidity;
    break;
  case DispIntentKind::HumiditySetpoint:
    if (!humInRange(intent.humidity_pct)) {
      return DispBuild::OutOfRange;
    }
    if (!humOn(s)) {
      return DispBuild::NotRunning;
    }
    set_hum = true;
    hum_pct = intent.humidity_pct;
    break;
  case DispIntentKind::PhototherapyOn:
    if (!photoInRange(intent.photo_minutes)) {
      return DispBuild::OutOfRange;
    }
    photo     = 1;
    photo_min = intent.photo_minutes;
    break;
  case DispIntentKind::PhototherapyOff:
    photo = 0;
    break;
  case DispIntentKind::TemperatureOnSkin:
    if (!probeValid(s)) {
      return DispBuild::NoProbe;
    }
    act |= kActTemperature;
    mode     = kModeSkin;
    skin_en  = 1;
    set_skin = true;
    break;
  case DispIntentKind::ModeAir:
    if (!airInRange(intent.air_tenths)) {
      return DispBuild::OutOfRange;
    }
    if (!tempOn(s)) {
      return DispBuild::NotRunning;
    }
    mode       = kModeAir;
    set_air    = true;
    air_tenths = intent.air_tenths;
    break;
  case DispIntentKind::ModeSkin:
    if (!tempOn(s)) {
      return DispBuild::NotRunning;
    }
    if (skin_en == 0) {
      return DispBuild::NotEnabled;
    }
    if (!probeValid(s)) {
      return DispBuild::NoProbe;
    }
    mode     = kModeSkin;
    set_skin = true;
    break;
  case DispIntentKind::SkinEnable:
    if (!probeValid(s)) {
      return DispBuild::NoProbe;
    }
    skin_en = 1;
    break;
  case DispIntentKind::SkinDisable:
    skin_en = 0;
    if (tempOn(s) && s.controlMode != kModeAir) {
      // Regulating by skin: it goes on by air, with the set point given.
      if (!airInRange(intent.air_tenths)) {
        return DispBuild::OutOfRange;
      }
      mode       = kModeAir;
      set_air    = true;
      air_tenths = intent.air_tenths;
    }
    break;
  case DispIntentKind::Language:
    if (!langValid(intent.language)) {
      return DispBuild::OutOfRange;
    }
    language = intent.language;
    break;
  default:
    return DispBuild::OutOfRange;
  }

  // What is switched off on top of the intent (finding PRB-135).
  if ((also_off & kDispAlsoOffTemperature) != 0) {
    act &= ~kActTemperature;
  }
  if ((also_off & kDispAlsoOffHumidity) != 0) {
    act &= ~kActHumidity;
  }
  if ((also_off & kDispAlsoOffPhototherapy) != 0) {
    photo     = 0;
    photo_min = 0;
  }

  if (out == nullptr || len == 0) {
    return DispBuild::TooLong;
  }

  // The air set point the intent sets is written from integer tenths, so 33.0
  // travels as "33.0" and is never rounded through a float.
  char air_txt[16];
  if (set_air) {
    snprintf(air_txt, sizeof(air_txt), "%d.%d", air_tenths / 10, air_tenths % 10);
  } else {
    snprintf(air_txt, sizeof(air_txt), "%.2f", s.airSetpoint);
  }
  char skin_txt[16];
  if (set_skin) {
    snprintf(skin_txt, sizeof(skin_txt), "%d.%d", kDispSkinFixedTenths / 10,
             kDispSkinFixedTenths % 10);
  } else {
    snprintf(skin_txt, sizeof(skin_txt), "%.2f", s.skinSetpoint);
  }
  char hum_txt[16];
  if (set_hum) {
    snprintf(hum_txt, sizeof(hum_txt), "%d", hum_pct);
  } else {
    snprintf(hum_txt, sizeof(hum_txt), "%.0f", s.humiditySetpoint);
  }

  // mute is always 0: the audio is paused alarm by alarm with
  // HMI,ALM_SILENCE (IEC 60601-1-8 6.8.1: pausing one condition must not
  // affect the signals of the others).
  const int n = snprintf(out, len, "HMI,%d,%d,%d,%s,%s,%s,%d,0,%d,%d\n", act, skin_en, mode, air_txt,
                         skin_txt, hum_txt, photo, language, photo_min);
  if (n <= 0 || static_cast<size_t>(n) >= len) {
    out[0] = '\0';
    return DispBuild::TooLong;
  }
  return DispBuild::Ok;
}

bool dispStateMatches(const DispState &state, const DispIntent &intent)
{
  switch (intent.kind) {
  case DispIntentKind::TemperatureOn:
    return tempOn(state) && state.controlMode == kModeAir &&
           toTenths(state.airSetpoint) == intent.air_tenths;
  case DispIntentKind::TemperatureOff:
    return !tempOn(state);
  case DispIntentKind::AirSetpoint:
    return tempOn(state) && toTenths(state.airSetpoint) == intent.air_tenths;
  case DispIntentKind::HumidityOn:
  case DispIntentKind::HumiditySetpoint:
    return humOn(state) && toPct(state.humiditySetpoint) == intent.humidity_pct;
  case DispIntentKind::HumidityOff:
    return !humOn(state);
  case DispIntentKind::PhototherapyOn: {
    // On, and a timer of about the minutes asked: photoTimeRemaining is MM.SS
    // and starts at (minutes - 1).59 once armed. The board re-arms only when
    // the minutes differ by more than 1 from what is left
    // (phototherapy_timer.h), so a session already this long counts too.
    if (state.phototherapy == 0) {
      return false;
    }
    const int left_min = static_cast<int>(state.photoTimeRemaining);
    return left_min >= intent.photo_minutes - 1 && left_min <= intent.photo_minutes;
  }
  case DispIntentKind::PhototherapyOff:
    return state.phototherapy == 0;
  case DispIntentKind::TemperatureOnSkin:
    return tempOn(state) && state.controlMode == kModeSkin && state.skinModeEnabled != 0 &&
           skinFixed(state);
  case DispIntentKind::ModeAir:
    return tempOn(state) && state.controlMode == kModeAir &&
           toTenths(state.airSetpoint) == intent.air_tenths;
  case DispIntentKind::ModeSkin:
    return tempOn(state) && state.controlMode == kModeSkin && skinFixed(state);
  case DispIntentKind::SkinEnable:
    return state.skinModeEnabled != 0;
  case DispIntentKind::SkinDisable:
    return state.skinModeEnabled == 0 && (!tempOn(state) || state.controlMode == kModeAir);
  case DispIntentKind::Language:
    return state.language == intent.language;
  default:
    return false;
  }
}

DispBuild DispCommandSender::submit(const DispIntent &intent, const DispState *state,
                                    uint32_t state_age_ms, uint32_t now_ms)
{
  DispIntent next = intent;
  unsigned also   = 0;
  bool rides      = false;
  // An order already on its way to the board: the state at hand may predate it.
  const bool in_flight = status_ == Status::Pending && (sent_once_ || after_sent_);
  if (status_ == Status::Pending) {
    also = also_off_;
    if (intent.kind != intent_.kind) {
      // Another kind of order while one is in flight: refused, never built on
      // a state that does not report the pending order yet (see the class).
      // Except the order to switch a therapy off, which always goes through.
      const unsigned off = offBit(intent.kind);
      if (off == 0) {
        return DispBuild::Busy;
      }
      if (therapyOf(intent_.kind) != off) {
        // It rides with the pending order, in the same line.
        next  = intent_;
        also |= off;
        rides = true;
      }
      // Otherwise the pending order is about that very therapy: the order to
      // switch it off takes its place.
    }
  }
  char line[kLineMax];
  DispBuild b = dispBuildCommand(state, state_age_ms, next, line, sizeof(line), also);
  if (b != DispBuild::Ok && rides && b != DispBuild::NoState && b != DispBuild::StaleState) {
    // The pending order no longer applies: the order to switch off goes alone.
    next = intent;
    also = also_off_;
    b    = dispBuildCommand(state, state_age_ms, next, line, sizeof(line), also);
  }
  if (b != DispBuild::Ok) {
    return b;
  }
  // A new intent of the same kind replaces the one pending: the operator's
  // last choice wins.
  status_     = Status::Pending;
  intent_     = next;
  also_off_   = also;
  after_sent_ = in_flight;
  started_ms_ = now_ms;
  sent_ms_    = now_ms;
  sent_once_  = false;
  for (size_t i = 0; i < kLineMax; ++i) {
    line_[i] = line[i];
  }
  return DispBuild::Ok;
}

const char *DispCommandSender::poll(const DispState *state, uint32_t state_age_ms, uint32_t now_ms)
{
  if (status_ != Status::Pending) {
    return nullptr;
  }
  const bool fresh = state != nullptr && state_age_ms <= kDispStateMaxAgeMs;
  // Confirmed only by a fresh state: an old one says nothing of the order.
  // After an order that was already sent, only a state received after the
  // line of this one went out (see the class).
  const bool newer = !after_sent_ ||
                     (sent_once_ && since(now_ms, sent_ms_) > 0 &&
                      state_age_ms < static_cast<uint32_t>(since(now_ms, sent_ms_)));
  if (fresh && newer && dispStateMatches(*state, intent_) && offsMatch(*state, also_off_)) {
    status_ = Status::Confirmed;
    return nullptr;
  }
  if (since(now_ms, started_ms_) >= static_cast<int32_t>(kGiveUpMs)) {
    // The screen tells the operator the order did not take.
    status_ = Status::Failed;
    return nullptr;
  }
  if (!fresh) {
    return nullptr; // A4: never a command on a missing or stale state
  }
  if (sent_once_ && since(now_ms, sent_ms_) < static_cast<int32_t>(kRepeatMs)) {
    return nullptr;
  }
  // Rebuilt on the newest state, so a field the board changed meanwhile (an
  // alarm that ended the phototherapy, another order) is not overwritten
  // with the value it had when the operator acted.
  DispBuild b = dispBuildCommand(state, state_age_ms, intent_, line_, sizeof(line_), also_off_);
  if (b != DispBuild::Ok && also_off_ != 0) {
    // The intent no longer applies, but what rides with it still has to be
    // switched off: the first of those orders takes its place.
    unsigned bit = 0;
    intent_      = offIntent(also_off_, &bit);
    also_off_ &= ~bit;
    b = dispBuildCommand(state, state_age_ms, intent_, line_, sizeof(line_), also_off_);
  }
  if (b != DispBuild::Ok) {
    // The intent no longer applies (e.g. a set point for a control the board
    // has switched off meanwhile): it cannot be carried out.
    status_ = Status::Failed;
    return nullptr;
  }
  sent_ms_   = now_ms;
  sent_once_ = true;
  return line_;
}

void DispCommandSender::acknowledge()
{
  if (status_ == Status::Confirmed || status_ == Status::Failed) {
    status_     = Status::Idle;
    also_off_   = 0;
    after_sent_ = false;
  }
}
