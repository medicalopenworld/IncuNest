#include "hmi_link.h"

#include <cmath>
#include <cstdio>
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

bool hmiParseCommand(const char *line, HmiCommand *out)
{
  int act = 0, skinE = 0, mode = 0, photo = 0, mute = 0, lang = 0;
  int photoMin = 0; // field 10 is optional
  double air = 0.0, skin = 0.0, hum = 0.0;
  const int parsed = sscanf(line, "HMI,%d,%d,%d,%lf,%lf,%lf,%d,%d,%d,%d", &act, &skinE, &mode,
                            &air, &skin, &hum, &photo, &mute, &lang, &photoMin);
  if (parsed < 9 || !photo_hmi_fields_valid(photo, photoMin) || !std::isfinite(air) ||
      !std::isfinite(skin) || !std::isfinite(hum)) {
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
  if (sscanf(line, "HMI,BOOT,%d,%d", &rst, &cnt) != 2) {
    return false;
  }
  *last_reset = rst;
  *boot_count = cnt;
  return true;
}

bool hmiParseSetTime(const char *line, uint32_t *epoch)
{
  int y = 0, mo = 0, d = 0, h = 0, mi = 0;
  char extra = 0;
  if (sscanf(line, "HMI,SET_TIME,%d,%d,%d,%d,%d%c", &y, &mo, &d, &h, &mi, &extra) != 5 || mo < 0 ||
      d < 0 || h < 0 || mi < 0) {
    return false;
  }
  return civil_to_unix_utc(y, static_cast<unsigned>(mo), static_cast<unsigned>(d),
                           static_cast<unsigned>(h), static_cast<unsigned>(mi), 0, 0, epoch);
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

HmiCommand hmiColdStartCommand(const DeviceSettings &s)
{
  HmiCommand c = {};
  // controlMode 1 = air, 0 = skin, as it is stored.
  c.controlMode = s.controlMode != 0 ? 1 : 0;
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
  // controlMode 1 = air, 0 = skin. Only the set point of the mode in use is
  // stored; the other stays 0, which the display does not adopt.
  const bool air    = s.controlMode != 0;
  c.controlMode     = air ? 1 : 0;
  c.skinModeEnabled = air ? 0 : 1;
  if (air) {
    c.desiredAirTemperature = static_cast<double>(s.desiredControlTemperature);
  } else {
    c.desiredSkinTemperature = static_cast<double>(s.desiredControlTemperature);
  }
  c.desiredHumidity = static_cast<double>(s.desiredControlHumidity);
  c.language        = s.language;
  *out              = c;
  return true;
}

int hmiResumedActuation(const DeviceSettings &s)
{
  return s.temperatureControl ? actuation::kTemperature : actuation::kOff;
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
    // window (finding H-03/H-57): 30 to 39 in air, 35 to 37.5 in skin.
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
  if (persisted->actuation != s->actuation) {
    kv.setU8(NS_STATE, KEY_ACTUATION, s->actuation);
    persisted->actuation = s->actuation;
  }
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
  if (persisted->phototherapy != cmd.phototherapyMode) {
    kv.setU8(NS_STATE, KEY_PHOTO_ACTIVE, static_cast<uint8_t>(cmd.phototherapyMode));
    persisted->phototherapy = cmd.phototherapyMode;
  }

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
