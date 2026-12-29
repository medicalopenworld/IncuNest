#include "hmi_link.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "civil_time.h"                         // civil_to_unix_utc
#include "control_types.h"                      // NUM_LANGUAGES
#include "kv_float.h"
#include "modules/control/photo_expiry_latch.h" // photo_hmi_fields_valid
#include "service_hours_proto.h"                // service_proto_is_req
#include "settings_keys.h"
// Last: its COMM_STATUS_* macros have the names of the enumerators of
// control_types.h, which must be read before.
#include "protocol.h"

using namespace settings_keys;

namespace {

bool startsWith(const char *line, const char *prefix)
{
  return strncmp(line, prefix, strlen(prefix)) == 0;
}

} // namespace

HmiLine hmiClassify(const char *line)
{
  if (line == nullptr || !startsWith(line, "HMI,")) {
    return HmiLine::Noise;
  }
  // Same order as parse_line() of the current firmware.
  if (strcmp(line, "HMI,RESTART_ACK") == 0) {
    return HmiLine::RestartAck;
  }
  if (startsWith(line, "HMI,BOOT,")) {
    return HmiLine::Boot;
  }
  if (strcmp(line, "HMI,UI_READY") == 0) {
    return HmiLine::UiReady;
  }
  if (strcmp(line, "HMI,REQ,STATE") == 0) {
    return HmiLine::ReqState;
  }
  if (startsWith(line, "HMI,HB,")) {
    return HmiLine::Heartbeat;
  }
  if (startsWith(line, "HMI,WIFI")) {
    return HmiLine::Wifi;
  }
  if (startsWith(line, "HMI,RTC_TIME,")) {
    return HmiLine::RtcTime;
  }
  if (startsWith(line, "HMI,SET_TIME,")) {
    return HmiLine::SetTime;
  }
  if (service_proto_is_req(line)) {
    return HmiLine::ServiceReq;
  }
  if (startsWith(line, "HMI,SERVICE_DONE")) {
    return HmiLine::ServiceDone;
  }
  // Longest names first: "HMI,ALM_RESET" is not a prefix of the others, but
  // keep it that way if a name is added.
  if (startsWith(line, "HMI,ALM_HISTORY_REQ")) {
    return HmiLine::AlmHistoryReq;
  }
  if (startsWith(line, "HMI,ALM_DESC_REQ")) {
    return HmiLine::AlmDescReq;
  }
  if (startsWith(line, "HMI,ALM_SILENCE")) {
    return HmiLine::AlmSilence;
  }
  if (startsWith(line, "HMI,ALM_RESET")) {
    return HmiLine::AlmReset;
  }
  if (startsWith(line, "HMI,ALM_TEST")) {
    return HmiLine::AlmTest;
  }
  if (startsWith(line, "HMI,PROFILE_") || startsWith(line, "HMI,WEIGHT_HISTORY_REQ")) {
    return HmiLine::Profile;
  }
  // The command line is the only one whose first field is a number.
  const char first = line[4];
  if ((first >= '0' && first <= '9') || first == '-') {
    return HmiLine::Command;
  }
  return HmiLine::Other;
}

bool hmiParseHeartbeat(const char *line, uint32_t *n)
{
  static const char kPrefix[] = "HMI,HB,";
  if (line == nullptr || n == nullptr || !startsWith(line, kPrefix)) {
    return false;
  }
  const char *d = line + sizeof(kPrefix) - 1;
  if (*d == '\0' || strlen(d) > 10) {
    return false;
  }
  uint64_t v = 0;
  for (const char *c = d; *c != '\0'; ++c) {
    if (*c < '0' || *c > '9') {
      return false;
    }
    v = v * 10 + static_cast<uint64_t>(*c - '0');
  }
  if (v > UINT32_MAX) {
    return false;
  }
  *n = static_cast<uint32_t>(v);
  return true;
}

namespace {

// One field of a command line, as text: no sign of its own but a leading
// minus, no spaces, no exponent, no "nan", "inf" or hexadecimal.
struct CmdField {
  const char *p;
  size_t n;
};

bool cmdFieldText(const CmdField &f, bool decimal, char *buf, size_t len)
{
  if (f.n == 0 || f.n >= len) {
    return false;
  }
  bool digit = false;
  bool point = false;
  for (size_t i = 0; i < f.n; ++i) {
    const char c = f.p[i];
    if (c >= '0' && c <= '9') {
      digit = true;
    } else if (c == '-' && i == 0) {
      // a leading minus only
    } else if (c == '.' && decimal && !point) {
      point = true;
    } else {
      return false;
    }
  }
  if (!digit) {
    return false;
  }
  memcpy(buf, f.p, f.n);
  buf[f.n] = '\0';
  return true;
}

// At most 9 characters: it cannot overflow a long.
bool cmdFieldInt(const CmdField &f, long lo, long hi, int *out)
{
  char buf[10];
  if (!cmdFieldText(f, false, buf, sizeof(buf))) {
    return false;
  }
  const long v = strtol(buf, nullptr, 10);
  if (v < lo || v > hi) {
    return false;
  }
  *out = static_cast<int>(v);
  return true;
}

bool cmdFieldDouble(const CmdField &f, double lo, double hi, double *out)
{
  char buf[16];
  if (!cmdFieldText(f, true, buf, sizeof(buf))) {
    return false;
  }
  const double v = strtod(buf, nullptr);
  if (!std::isfinite(v) || v < lo || v > hi) {
    return false;
  }
  *out = v;
  return true;
}

} // namespace

// Every field is checked, and the line must hold the ten fields and nothing
// else (findings PRB-122, PRB-123 and PRB-136). The line has no checksum: a damaged
// character must not become an order. And the display of IncuNest-DC builds
// its next order on the echo of this one and does not repeat it (DIF-24), so
// a wrong value taken here would stay, and one outside what the display reads
// in CTRL,STATE (dispParseState()) would make it drop every state line.
bool hmiParseCommand(const char *line, HmiCommand *out)
{
  constexpr int kFields = 10;
  constexpr char kPrefix[] = "HMI,";
  if (strncmp(line, kPrefix, sizeof(kPrefix) - 1) != 0) {
    return false;
  }
  CmdField f[kFields];
  const char *p = line + sizeof(kPrefix) - 1;
  for (int i = 0; i < kFields; ++i) {
    f[i].p = p;
    while (*p != '\0' && *p != ',' && *p != '\r' && *p != '\n') {
      ++p;
    }
    f[i].n = static_cast<size_t>(p - f[i].p);
    if (i < kFields - 1) {
      if (*p != ',') {
        return false; // fewer than ten fields
      }
      ++p;
    }
  }
  while (*p == '\r' || *p == '\n') {
    ++p;
  }
  if (*p != '\0') {
    return false; // an eleventh field, or another line glued to this one
  }

  int act = 0, skinE = 0, mode = 0, photo = 0, mute = 0, lang = 0, photoMin = 0;
  double air = 0.0, skin = 0.0, hum = 0.0;
  // The set points: what the display reads back in CTRL,STATE (0 to 100).
  // Their own windows are for hmiApplyCommand(), which keeps the previous
  // value and says so. The language too: one that is not a language is not
  // adopted there, and the rest of the order is.
  if (!cmdFieldInt(f[0], actuation::kOff, actuation::kTempAndHumidity, &act) ||
      !cmdFieldInt(f[1], 0, 1, &skinE) || !cmdFieldInt(f[2], 0, 1, &mode) ||
      !cmdFieldDouble(f[3], 0.0, 100.0, &air) || !cmdFieldDouble(f[4], 0.0, 100.0, &skin) ||
      !cmdFieldDouble(f[5], 0.0, 100.0, &hum) || !cmdFieldInt(f[6], 0, 1, &photo) ||
      // `mute` paused the audio of every alarm at once in the current
      // firmware. This display always sends 0 (it silences alarm by alarm,
      // HMI,ALM_SILENCE): anything else is a damaged line.
      !cmdFieldInt(f[7], 0, 0, &mute) || !cmdFieldInt(f[8], 0, 255, &lang) ||
      !cmdFieldInt(f[9], 0, PHOTO_TIMER_MAX_MINUTES, &photoMin) ||
      !photo_hmi_fields_valid(photo, photoMin)) {
    return false;
  }
  out->actuation              = act;
  out->skinModeEnabled        = skinE;
  out->controlMode            = mode;
  out->desiredAirTemperature  = air;
  out->desiredSkinTemperature = skin;
  out->desiredHumidity        = hum;
  out->phototherapyMode       = photo;
  out->muteAlarm              = mute;
  out->language               = lang;
  out->photoMinutesRemaining  = photoMin;
  return true;
}

bool hmiParseBoot(const char *line, int *last_reset, int *boot_count)
{
  int rst = 0, cnt = 0;
  if (sscanf(line, "HMI,BOOT,%9d,%9d", &rst, &cnt) != 2) {
    return false;
  }
  *last_reset = rst;
  *boot_count = cnt;
  return true;
}

bool hmiParseSetTime(const char *line, uint32_t *epoch_utc, int *tz_quarters)
{
  constexpr int kFields    = 6;
  constexpr char kPrefix[] = "HMI,SET_TIME,";
  if (strncmp(line, kPrefix, sizeof(kPrefix) - 1) != 0) {
    return false;
  }
  CmdField f[kFields];
  const char *p = line + sizeof(kPrefix) - 1;
  for (int i = 0; i < kFields; ++i) {
    f[i].p = p;
    while (*p != '\0' && *p != ',' && *p != '\r' && *p != '\n') {
      ++p;
    }
    f[i].n = static_cast<size_t>(p - f[i].p);
    if (i < kFields - 1) {
      if (*p != ',') {
        return false; // fewer than six fields: also the order without a zone
      }
      ++p;
    }
  }
  while (*p == '\r' || *p == '\n') {
    ++p;
  }
  if (*p != '\0') {
    return false;
  }
  int y = 0, mo = 0, d = 0, h = 0, mi = 0, tzq = 0;
  if (!cmdFieldInt(f[0], 2021, 2099, &y) || !cmdFieldInt(f[1], 1, 12, &mo) ||
      !cmdFieldInt(f[2], 1, 31, &d) || !cmdFieldInt(f[3], 0, 23, &h) || !cmdFieldInt(f[4], 0, 59, &mi) ||
      !cmdFieldInt(f[5], PROTO_TZ_QUARTERS_MIN, PROTO_TZ_QUARTERS_MAX, &tzq)) {
    return false;
  }
  // The day against its month: civil_to_unix_utc() would take the 30th of
  // February as the 2nd of March.
  static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap            = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
  if (d > kDays[mo - 1] + ((mo == 2 && leap) ? 1 : 0)) {
    return false;
  }
  // civil_to_unix_utc() takes the zone off: the result is UTC. It refuses an
  // instant before 2021.
  if (!civil_to_unix_utc(y, static_cast<unsigned>(mo), static_cast<unsigned>(d),
                         static_cast<unsigned>(h), static_cast<unsigned>(mi), 0, tzq, epoch_utc)) {
    return false;
  }
  *tz_quarters = tzq;
  return true;
}

size_t hmiLineTag(const char *line, char *out, size_t len)
{
  if (len == 0) {
    return 0;
  }
  // "HMI," and then the name, up to the next comma.
  size_t i      = 0;
  int commas    = 0;
  for (; line[i] != '\0' && i + 1 < len; i++) {
    const char c = line[i];
    if (c == ',' && ++commas == 2) {
      break;
    }
    // Printable and free of what would break the JSON it is shown in.
    out[i] = (c >= 0x20 && c < 0x7F && c != '"' && c != '\\') ? c : '?';
  }
  out[i] = '\0';
  return i;
}

// The stored set points, in the fields the display reads them from. Only the
// temperature set point of the mode in use is stored; the other stays 0,
// which the display takes as "none".
static void storedSetpoints(const DeviceSettings &s, HmiCommand *c)
{
  if (s.controlMode != 0) {
    c->desiredAirTemperature = static_cast<double>(s.desiredControlTemperature);
  } else {
    c->desiredSkinTemperature = static_cast<double>(s.desiredControlTemperature);
  }
  c->desiredHumidity = static_cast<double>(s.desiredControlHumidity);
}

HmiCommand hmiColdStartCommand(const DeviceSettings &s)
{
  HmiCommand c = {};
  // controlMode 1 = air, 0 = skin, as it is stored.
  c.controlMode = s.controlMode != 0 ? 1 : 0;
  // The set points last used, for the display to propose them (finding
  // PRB-139). They switch nothing on: the actuation stays off, and the board
  // takes a set point only from an order that runs the control.
  storedSetpoints(s, &c);
  // The language of CTRL,STATE is the applied one, not this echo: 1 as in
  // the current firmware.
  c.language = 1;
  return c;
}

bool hmiResumeCommand(const DeviceSettings &s, HmiCommand *out)
{
  if (!s.temperatureControl) {
    return false;
  }
  HmiCommand c = {};
  c.actuation  = actuation::kTemperature;
  // controlMode 1 = air, 0 = skin.
  const bool air    = s.controlMode != 0;
  c.controlMode     = air ? 1 : 0;
  c.skinModeEnabled = air ? 0 : 1;
  storedSetpoints(s, &c);
  c.language = s.language;
  *out              = c;
  return true;
}

int hmiResumedActuation(const DeviceSettings &s)
{
  return s.temperatureControl ? actuation::kTemperature : actuation::kOff;
}

// One of the two orders that a reset resumes (mb_state/actuation and
// mb_state/photo_active), written when it differs from what is stored. A
// write that fails leaves it marked as not stored (finding PRB-128): taken as
// stored, an order to switch off whose write failed would be resumed as ON
// by the next reset that restores.
static void storeOrder(KvStore &kv, const char *key, int value, int *stored, HmiPersisted *persisted)
{
  if (*stored == value) {
    return;
  }
  if (kv.setU8(NS_STATE, key, static_cast<uint8_t>(value)) == KvStatus::Ok) {
    *stored = value;
  } else {
    persisted->retry = true;
  }
}

bool hmiStorePending(const DeviceSettings &s, HmiPersisted *persisted, KvStore &kv)
{
  if (!persisted->retry) {
    return true;
  }
  persisted->retry = false;
  storeOrder(kv, KEY_ACTUATION, s.actuation, &persisted->actuation, persisted);
  storeOrder(kv, KEY_PHOTO_ACTIVE, s.phototherapy ? 1 : 0, &persisted->phototherapy, persisted);
  return !persisted->retry;
}

bool hmiTherapyInterrupted(const DeviceSettings &s, bool restore_state, bool photo_dropped)
{
  if (restore_state) {
    return false;
  }
  const bool control = s.actuation == actuation::kTemperature ||
                       s.actuation == actuation::kHumidity ||
                       s.actuation == actuation::kTempAndHumidity;
  return control || photo_dropped;
}

void hmiStoreSessionOrder(const HmiCommand &last, DeviceSettings *s, HmiPersisted *persisted,
                          KvStore &kv)
{
  const bool known = last.actuation >= actuation::kOff && last.actuation <= actuation::kTempAndHumidity;
  s->actuation     = static_cast<uint8_t>(known ? last.actuation : actuation::kOff);
  storeOrder(kv, KEY_ACTUATION, s->actuation, &persisted->actuation, persisted);
  storeOrder(kv, KEY_PHOTO_ACTIVE, s->phototherapy ? 1 : 0, &persisted->phototherapy, persisted);
}

// The temperature set point of an order, on the applied state. Taken only
// while the temperature control runs, as in the current firmware.
static void adoptTemperatureSetpoint(const HmiCommand &cmd, DeviceSettings *s, KvStore &kv,
                                     HmiApplyResult *result)
{
  HmiApplyResult &r = *result;
  float setpoint = s->desiredControlTemperature;
  if (s->temperatureControl) {
    // controlMode 1 = air, 0 = skin (main.cpp:1295). Each mode has its own
    // window (finding PRB-03/PRB-57): 30 to 39 in air, 35 to 37.5 in skin.
    const double requested = s->controlMode ? cmd.desiredAirTemperature
                                            : cmd.desiredSkinTemperature;
    if (settingsSetpointInRange(s->controlMode, requested)) {
      setpoint = static_cast<float>(requested);
    } else {
      r.setpointRejected = true;
    }
  }
  // What stays must be a set point of the mode in use. The one of before is,
  // unless the mode has just changed and it belonged to the other mode (32 in
  // air, then skin): the new mode then takes its own default, never a value
  // outside its window.
  if (!settingsSetpointInRange(s->controlMode, static_cast<double>(setpoint))) {
    setpoint = settingsDefaultSetpoint(s->controlMode);
  }
  if (setpoint != s->desiredControlTemperature) {
    s->desiredControlTemperature = setpoint;
    kvSetFloat(kv, NS_CFG, KEY_CTRL_TEMP, setpoint);
    r.setpointChanged = true;
  }
}

bool hmiReviewTemperatureBlock(const HmiCommand &last, bool temperature_blocked, DeviceSettings *s,
                               KvStore &kv)
{
  // The order of this session, never what is stored: after a cold start
  // s->actuation still holds the order of before the unit was switched off,
  // and nothing may go on by itself then. `last` is all off until the display
  // sends an order or a reset resumes one (hmiColdStartCommand()).
  const uint8_t order = static_cast<uint8_t>(last.actuation);
  const bool ordered  = order == s->actuation && (order == actuation::kTemperature ||
                                                  order == actuation::kTempAndHumidity);
  const bool wanted  = ordered && !temperature_blocked;
  if (wanted == s->temperatureControl) {
    return false;
  }
  s->temperatureControl = wanted;
  if (wanted) {
    HmiApplyResult r = {};
    adoptTemperatureSetpoint(last, s, kv, &r);
  }
  return true;
}

HmiApplyResult hmiApplyCommand(const HmiCommand &cmd, bool temperature_blocked, DeviceSettings *s,
                               HmiPersisted *persisted, KvStore &kv)
{
  HmiApplyResult r = {};

  const bool was_off = s->actuation == actuation::kOff;
  s->actuation       = static_cast<uint8_t>(cmd.actuation);
  storeOrder(kv, KEY_ACTUATION, s->actuation, &persisted->actuation, persisted);
  r.actuationTurnedOn = was_off && s->actuation != actuation::kOff;

  const uint8_t mode = static_cast<uint8_t>(cmd.controlMode);
  if (s->controlMode != mode) {
    s->controlMode = mode;
    kv.setU8(NS_CFG, KEY_CTRL_MODE, mode);
    r.modeChanged = true;
  }

  switch (s->actuation) {
  case actuation::kTemperature:
    s->temperatureControl = !temperature_blocked;
    s->humidityControl    = false;
    break;
  case actuation::kHumidity:
    s->temperatureControl = false;
    s->humidityControl    = true;
    break;
  case actuation::kTempAndHumidity:
    s->temperatureControl = !temperature_blocked;
    s->humidityControl    = true;
    break;
  default:
    s->temperatureControl = false;
    s->humidityControl    = false;
    break;
  }

  adoptTemperatureSetpoint(cmd, s, kv, &r);
  if (s->humidityControl) {
    // Stored with putUChar: the fraction is dropped, as in the current firmware.
    // Out of 0..100 it is ignored: converting such a double to uint8_t is
    // undefined behaviour.
    const bool humidity_ok = cmd.desiredHumidity >= 0.0 && cmd.desiredHumidity <= 100.0;
    const uint8_t humidity = humidity_ok ? static_cast<uint8_t>(cmd.desiredHumidity) : 0;
    if (!humidity_ok) {
      r.humidityRejected = true;
    } else if (humidity != s->desiredControlHumidity) {
      s->desiredControlHumidity = humidity;
      kv.setU8(NS_CFG, KEY_CTRL_HUM, humidity);
      r.humidityChanged = true;
    }
  }

  // The order of the display is stored, not what the lamp does (main.cpp:1350).
  s->phototherapy = cmd.phototherapyMode != 0;
  storeOrder(kv, KEY_PHOTO_ACTIVE, s->phototherapy ? 1 : 0, &persisted->phototherapy, persisted);

  // A language that is not one is not adopted (the current firmware takes
  // any number, and its alarm texts then fall back to English while the
  // state reports a language the display cannot read): the rest of the
  // command is applied and the language stays as it was.
  if (cmd.language >= 0 && cmd.language < NUM_LANGUAGES) {
    const uint8_t language = static_cast<uint8_t>(cmd.language);
    if (s->language != language) {
      s->language       = language;
      r.languageChanged = true;
    }
  }
  return r;
}

size_t hmiFormatState(char *buf, size_t len, const HmiStateFields &f)
{
  const int n = snprintf(
      buf, len,
      "CTRL,STATE,%d,%d,%.2f,%.2f,%.0f,%d,%d,%ld,%d,%c,%s,%d,%d,%d,%.2f,%d,%d,0x%X,0x%X,%d,%d,%d,0x%X,%u\n",
      f.actuation, f.controlMode, f.airSetpoint, f.skinSetpoint, f.humiditySetpoint,
      f.phototherapy, f.audioSilenced, f.serialNumber, f.hwNumber, f.hwRevision, f.fwVersion,
      f.alarmCount, f.skinModeEnabled, f.commStatus, f.photoTimeRemaining, f.language,
      f.skinProbeState, f.alarmBitmask, f.silencedBitmask, f.alarmTest, f.silenceLeftS, f.linkBars,
      f.latchedBitmask, f.activeSeq);
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}

size_t hmiFormatNet(char *buf, size_t len, int modem)
{
  const int n = snprintf(buf, len, "CTRL,NET,%d\n", modem);
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}

bool hmiBattDue(const HmiBattSent &sent, uint32_t report, bool state_requested, uint32_t now_ms)
{
  if (((report >> 16) & 0xFFu) == PROTO_BATT_STATE_UNKNOWN) {
    return false;
  }
  const bool changed = !sent.once || ((report ^ sent.report) & 0xFFFF00u) != 0;
  return changed || state_requested ||
         static_cast<uint32_t>(now_ms - sent.ms) >= PROTO_BATT_PERIOD_MS;
}

size_t hmiFormatBatt(char *buf, size_t len, uint32_t report)
{
  const int n = snprintf(buf, len, "CTRL,BATT,%u,%u,%u\n",
                         static_cast<unsigned>((report >> 16) & 0xFFu),
                         static_cast<unsigned>((report >> 8) & 0xFFu),
                         static_cast<unsigned>(report & 0xFFu));
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}
