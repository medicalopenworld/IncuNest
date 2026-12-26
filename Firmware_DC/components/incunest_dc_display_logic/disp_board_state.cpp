#include "disp_board_state.h"

#include <cerrno>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "control_types.h" // NUM_LANGUAGES
// Last: its COMM_STATUS_* macros have the names of the enumerators of
// control_types.h, which must be read before.
#include "protocol.h"

namespace {

// Highest value of the skinProbeState field: SKIN_PROBE_UNSTABLE of
// Firmware/shared/include/protocol.h (0 not connected .. 6 unstable). The DC
// protocol.h only names the two values the DC board sends today.
constexpr long kSkinProbeStateMax = 6;
// Highest value of commStatus: COMM_STATUS_WIFI_SERVER.
constexpr long kCommStatusMax = COMM_STATUS_WIFI_SERVER;
// linkBars: 0..4 bars, or -1 when unknown (PROTOCOL.md v2.6.0).
constexpr long kLinkBarsMin = -1;
constexpr long kLinkBarsMax = 4;
// photoTimeRemaining is MM.SS (phototherapy_timer.h, remainingField()); the
// longest session is 600 min.
constexpr double kPhotoFieldMax = 600.59;
// A set point outside this is not a set point of an incubator: the line is
// damaged. Wide on purpose: the display must show what the board holds, even a
// value it would not let the operator set (the board does not clip yet, B2 of
// the plan), not hide it.
constexpr double kSetpointMin = 0.0;
constexpr double kSetpointMax = 100.0;
// Humidity reading: 0..100 %, or PROTO_TEL_HUM_UNAVAILABLE.
constexpr long kHumMax = 100;
// "unknown" value of alarmBitmask when a board does not send it (fields < 18):
// the value the current display gives it (CommTask.cpp, "Valor nulo si no
// viene"); disp_alarm_view.cpp then takes the presence from the CTRL,ALM lines.
constexpr uint32_t kBitmaskUnknown = 0xFFFFFFFFu;

struct Field {
  const char *p;
  size_t n;
};

// Splits what follows `prefix` into fields separated by commas. Returns how
// many there are, or -1 when the line does not start with the prefix or has
// more than max_fields (text after the last field).
int splitFields(const char *line, const char *prefix, Field *f, int max_fields)
{
  if (line == nullptr) {
    return -1;
  }
  const size_t pl = strlen(prefix);
  if (strncmp(line, prefix, pl) != 0) {
    return -1;
  }
  const char *p = line + pl;
  int n         = 0;
  for (;;) {
    if (n == max_fields) {
      return -1;
    }
    const char *comma = strchr(p, ',');
    f[n].p            = p;
    f[n].n            = comma != nullptr ? static_cast<size_t>(comma - p) : strlen(p);
    ++n;
    if (comma == nullptr) {
      return n;
    }
    p = comma + 1;
  }
}

// Copies a field into buf, NUL-terminated. false if it is empty or too long.
bool copyField(const Field &f, char *buf, size_t len)
{
  if (f.n == 0 || f.n >= len) {
    return false;
  }
  memcpy(buf, f.p, f.n);
  buf[f.n] = '\0';
  return true;
}

// A decimal integer: an optional '-' and digits, nothing else (strtol alone
// would take spaces, '+' and stop silently at the first wrong character).
bool parseLong(const Field &f, long min, long max, long *out)
{
  char buf[24];
  if (!copyField(f, buf, sizeof(buf))) {
    return false;
  }
  const char *d = buf[0] == '-' ? buf + 1 : buf;
  if (*d == '\0') {
    return false;
  }
  for (const char *c = d; *c != '\0'; ++c) {
    if (*c < '0' || *c > '9') {
      return false;
    }
  }
  errno        = 0;
  char *end    = nullptr;
  const long v = strtol(buf, &end, 10);
  if (errno != 0 || *end != '\0' || v < min || v > max) {
    return false;
  }
  *out = v;
  return true;
}

bool parseInt(const Field &f, long min, long max, int *out)
{
  long v = 0;
  if (!parseLong(f, min, max, &v)) {
    return false;
  }
  *out = static_cast<int>(v);
  return true;
}

// An unsigned decimal of 32 bits (%u, %lu of the board).
bool parseU32(const Field &f, uint32_t *out)
{
  char buf[16];
  if (!copyField(f, buf, sizeof(buf))) {
    return false;
  }
  for (const char *c = buf; *c != '\0'; ++c) {
    if (*c < '0' || *c > '9') {
      return false;
    }
  }
  errno                      = 0;
  char *end                  = nullptr;
  const unsigned long long v = strtoull(buf, &end, 10);
  if (errno != 0 || *end != '\0' || v > 0xFFFFFFFFull) {
    return false;
  }
  *out = static_cast<uint32_t>(v);
  return true;
}

// 0x%X of the board: "0x" and 1 to 8 hexadecimal digits.
bool parseHex32(const Field &f, uint32_t *out)
{
  char buf[16];
  if (!copyField(f, buf, sizeof(buf))) {
    return false;
  }
  if (buf[0] != '0' || (buf[1] != 'x' && buf[1] != 'X')) {
    return false;
  }
  const char *d   = buf + 2;
  const size_t nd = strlen(d);
  if (nd == 0 || nd > 8) {
    return false;
  }
  for (const char *c = d; *c != '\0'; ++c) {
    const bool hex = (*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'f') || (*c >= 'A' && *c <= 'F');
    if (!hex) {
      return false;
    }
  }
  *out = static_cast<uint32_t>(strtoul(d, nullptr, 16));
  return true;
}

// A finite decimal number (%.1f, %.2f, %.0f of the board). The characters are
// checked first: strtod would also take "nan", "inf", hexadecimal floats and
// leading spaces, and none of them is a field the board writes.
bool parseDouble(const Field &f, double min, double max, double *out)
{
  char buf[32];
  if (!copyField(f, buf, sizeof(buf))) {
    return false;
  }
  if (!((buf[0] >= '0' && buf[0] <= '9') || buf[0] == '-')) {
    return false;
  }
  for (const char *c = buf; *c != '\0'; ++c) {
    if (strchr("0123456789.-+eE", *c) == nullptr) {
      return false;
    }
  }
  errno          = 0;
  char *end      = nullptr;
  const double v = strtod(buf, &end);
  if (errno != 0 || *end != '\0' || !std::isfinite(v) || v < min || v > max) {
    return false;
  }
  *out = v;
  return true;
}

bool printable(const Field &f)
{
  for (size_t i = 0; i < f.n; ++i) {
    if (f.p[i] < 0x20 || f.p[i] > 0x7E) {
      return false;
    }
  }
  return true;
}

} // namespace

bool dispParseTel(const char *line, DispTel *out)
{
  // CTRL,TEL,%.1f,%.1f,%d,%d: exactly four fields, as send_tel_to_hmi()
  // writes them. The fifth field of PROTOCOL.md is sent by no board (B1 of
  // the plan) and is taken as text after the last field.
  Field f[4];
  if (splitFields(line, "CTRL,TEL,", f, 4) != 4) {
    return false;
  }
  double air = 0.0, skin = 0.0;
  int hum = 0, comm = 0;
  // Any finite temperature: below -900 is the sentinel "no valid measurement"
  // (PROTO_TEL_TEMP_UNAVAILABLE, protocol.h), shown as "--".
  if (!parseDouble(f[0], -1.0e6, 1.0e6, &air) || !parseDouble(f[1], -1.0e6, 1.0e6, &skin) ||
      !parseInt(f[2], PROTO_TEL_HUM_UNAVAILABLE, kHumMax, &hum) ||
      !parseInt(f[3], COMM_STATUS_NONE, kCommStatusMax, &comm)) {
    return false;
  }
  DispTel t    = {};
  t.air_valid  = !PROTO_TEL_TEMP_IS_UNAVAILABLE(air);
  t.air_c      = static_cast<float>(air);
  t.skin_valid = !PROTO_TEL_TEMP_IS_UNAVAILABLE(skin);
  t.skin_c     = static_cast<float>(skin);
  t.hum_valid  = hum != PROTO_TEL_HUM_UNAVAILABLE;
  t.hum_pct    = hum;
  *out         = t;
  return true;
}

bool dispParseDuty(const char *line, DispDuty *out)
{
  Field f[2];
  if (splitFields(line, "CTRL,DUTY,", f, 2) != 2) {
    return false;
  }
  DispDuty d = {};
  if (!parseInt(f[0], 0, 255, &d.heater) || !parseInt(f[1], 0, 255, &d.humidifier)) {
    return false;
  }
  *out = d;
  return true;
}

bool dispParseNet(const char *line, uint8_t *modem)
{
  Field f[1];
  int v = 0;
  if (splitFields(line, "CTRL,NET,", f, 1) != 1 || !parseInt(f[0], NET_MODEM_OFF, NET_MODEM_NO_DATA, &v)) {
    return false;
  }
  *modem = static_cast<uint8_t>(v);
  return true;
}

bool dispParseTime(const char *line, DispTime *out)
{
  // CTRL,TIME,epoch[,tzq,tzsrc,src]: the last three are optional
  // (PROTOCOL.md, "tzq/tzsrc/src son opcionales"); an older board sends only
  // the epoch, read as tzsrc = 0 and src = 0, as the current display does.
  Field f[4];
  const int n = splitFields(line, "CTRL,TIME,", f, 4);
  if (n < 1) {
    return false;
  }
  DispTime t = {};
  if (!parseU32(f[0], &t.epoch)) {
    return false;
  }
  if (t.epoch != 0 && (t.epoch < PROTO_EPOCH_MIN || t.epoch >= PROTO_EPOCH_MAX)) {
    return false;
  }
  t.tz_quarters = 0;
  t.tz_source   = TZ_SOURCE_NONE;
  t.time_source = PROTO_TIME_SOURCE_NONE;
  if (n >= 2 && !parseInt(f[1], PROTO_TZ_QUARTERS_MIN, PROTO_TZ_QUARTERS_MAX, &t.tz_quarters)) {
    return false;
  }
  if (n >= 3 && !parseInt(f[2], TZ_SOURCE_NONE, TZ_SOURCE_MANUAL, &t.tz_source)) {
    return false;
  }
  if (n >= 4 && !parseInt(f[3], PROTO_TIME_SOURCE_NONE, PROTO_TIME_SOURCE_MANUAL, &t.time_source)) {
    return false;
  }
  *out = t;
  return true;
}

bool dispParseState(const char *line, DispState *out)
{
  constexpr int kMinFields = 12;
  constexpr int kMaxFields = 24;
  Field f[kMaxFields];
  const int n = splitFields(line, "CTRL,STATE,", f, kMaxFields);
  if (n < kMinFields) {
    return false;
  }

  DispState s = {};
  s.fields    = n;
  long sn     = 0;
  // Fields 1..12: every board sends them.
  if (!parseInt(f[0], 0, 3, &s.actuation) ||  // actuation::kOff..kTempAndHumidity
      !parseInt(f[1], 0, 1, &s.controlMode) || // 0 skin, 1 air
      !parseDouble(f[2], kSetpointMin, kSetpointMax, &s.airSetpoint) ||
      !parseDouble(f[3], kSetpointMin, kSetpointMax, &s.skinSetpoint) ||
      !parseDouble(f[4], kSetpointMin, kSetpointMax, &s.humiditySetpoint) ||
      !parseInt(f[5], 0, 1, &s.phototherapy) || !parseInt(f[6], 0, 1, &s.audioSilenced) ||
      !parseLong(f[7], LONG_MIN, LONG_MAX, &sn) || !parseInt(f[8], 0, INT_MAX, &s.hwNumber)) {
    return false;
  }
  s.serialNumber = sn;
  // hwRevision: one printable character (%c), never the separator.
  if (f[9].n != 1 || !printable(f[9])) {
    return false;
  }
  s.hwRevision = f[9].p[0];
  // fwVersion: printable text that fits (the current display reads %19[^,]
  // and would take a longer one cut short; here it rejects the line).
  if (f[10].n >= sizeof(s.fwVersion) || !printable(f[10])) {
    return false;
  }
  memcpy(s.fwVersion, f[10].p, f[10].n);
  s.fwVersion[f[10].n] = '\0';
  if (!parseInt(f[11], 0, ALARM_COUNT, &s.alarmCount)) {
    return false;
  }

  // Fields 13..24 may be missing at the end (older boards). Each default is
  // the value the current display gives the field when it is missing
  // (Firmware/Display_HMI/src/tasks/CommTask.cpp, CTRL,STATE). Where the
  // current display keeps the value it had, the default is the one it starts
  // with (its zero-initialised ctrl_state_msg), since this parser keeps no
  // memory of the previous line.
  s.skinModeEnabled    = 0;                        // 13: kept by the current display, starts at 0
  s.commStatus         = COMM_STATUS_NONE;         // 14: COMM_STATUS_NONE
  s.photoTimeRemaining = 0.0;                      // 15: 0 min 0 s
  s.language           = SPANISH;                  // 16: kept by the current display, starts at 0
  s.skinProbeState     = SKIN_PROBE_NOT_CONNECTED; // 17: g_skinProbeState starts NOT_CONNECTED
  s.alarmBitmask       = kBitmaskUnknown;          // 18: (uint32_t)-1, "unknown"
  s.silencedBitmask    = 0;                        // 19: none silenced
  s.alarmTest          = ALARM_TEST_IDLE;          // 20: no test running
  s.silenceLeftS       = 0;                        // 21: no countdown
  s.linkBars           = -1;                       // 22: unknown, not 0 bars
  s.latchedBitmask     = 0;                        // 23: nothing latched (no reset offered)
  s.activeSeq          = 0;                        // 24: fields < 24 means "unknown", not "nobody"

  if (n >= 13 && !parseInt(f[12], 0, 1, &s.skinModeEnabled)) {
    return false;
  }
  if (n >= 14 && !parseInt(f[13], COMM_STATUS_NONE, kCommStatusMax, &s.commStatus)) {
    return false;
  }
  if (n >= 15 && !parseDouble(f[14], 0.0, kPhotoFieldMax, &s.photoTimeRemaining)) {
    return false;
  }
  if (n >= 16 && !parseInt(f[15], 0, NUM_LANGUAGES - 1, &s.language)) {
    return false;
  }
  if (n >= 17 && !parseInt(f[16], SKIN_PROBE_NOT_CONNECTED, kSkinProbeStateMax, &s.skinProbeState)) {
    return false;
  }
  if (n >= 18 && !parseHex32(f[17], &s.alarmBitmask)) {
    return false;
  }
  if (n >= 19 && !parseHex32(f[18], &s.silencedBitmask)) {
    return false;
  }
  if (n >= 20) {
    // ALARM_PRIORITY_LOW..HIGH while the alarm test runs, ALARM_TEST_IDLE when not.
    if (!parseInt(f[19], 0, ALARM_TEST_IDLE, &s.alarmTest) ||
        (s.alarmTest > ALARM_PRIORITY_HIGH && s.alarmTest != ALARM_TEST_IDLE)) {
      return false;
    }
  }
  if (n >= 21 && !parseInt(f[20], 0, INT_MAX, &s.silenceLeftS)) {
    return false;
  }
  if (n >= 22 && !parseInt(f[21], kLinkBarsMin, kLinkBarsMax, &s.linkBars)) {
    return false;
  }
  if (n >= 23 && !parseHex32(f[22], &s.latchedBitmask)) {
    return false;
  }
  if (n >= 24 && !parseU32(f[23], &s.activeSeq)) {
    return false;
  }
  *out = s;
  return true;
}

bool dispParseAlarm(const char *line, DispAlarm *out)
{
  // CTRL,ALM,<id>,<title>,<desc>,<active>,<priority>. The title holds no
  // comma (alarm_text.h); the description may, so after the title the last
  // two fields are taken from the end and the description is what lies
  // between. The priority is required: every DC board sends it, and without
  // it the display would have to guess a priority (P-8 of the plan).
  static const char kPrefix[] = "CTRL,ALM,";
  if (line == nullptr || strncmp(line, kPrefix, sizeof(kPrefix) - 1) != 0) {
    return false;
  }
  const char *p        = line + sizeof(kPrefix) - 1;
  const char *c_id     = strchr(p, ',');
  if (c_id == nullptr) {
    return false;
  }
  const char *c_title  = strchr(c_id + 1, ',');
  const char *c_prio   = strrchr(p, ',');
  if (c_title == nullptr || c_prio == nullptr || c_prio <= c_title) {
    return false;
  }
  // The comma before <active>: the last one before c_prio.
  const char *c_active = nullptr;
  for (const char *q = c_prio - 1; q >= c_title; --q) {
    if (*q == ',') {
      c_active = q;
      break;
    }
  }
  if (c_active == nullptr || c_active == c_title) {
    // Only four fields after the id: no description, or no priority.
    return false;
  }

  const Field f_id     = {p, static_cast<size_t>(c_id - p)};
  const Field f_title  = {c_id + 1, static_cast<size_t>(c_title - c_id - 1)};
  const Field f_desc   = {c_title + 1, static_cast<size_t>(c_active - c_title - 1)};
  const Field f_active = {c_active + 1, static_cast<size_t>(c_prio - c_active - 1)};
  const Field f_prio   = {c_prio + 1, strlen(c_prio + 1)};

  DispAlarm a = {};
  int active  = 0;
  if (!parseInt(f_id, ALARM_NONE + 1, ALARM_COUNT - 1, &a.id) || !parseInt(f_active, 0, 1, &active) ||
      !parseInt(f_prio, ALARM_PRIORITY_LOW, ALARM_PRIORITY_HIGH, &a.priority)) {
    return false;
  }
  // Texts longer than their field are not cut here: the board never writes
  // one (hmiFormatAlarm() cuts them), so the line is damaged.
  if (f_title.n > ALARM_TITLE_MAX_CHARS || f_desc.n > ALARM_DESC_MAX_CHARS || !printable(f_title) ||
      !printable(f_desc)) {
    return false;
  }
  memcpy(a.title, f_title.p, f_title.n);
  a.title[f_title.n] = '\0';
  memcpy(a.desc, f_desc.p, f_desc.n);
  a.desc[f_desc.n] = '\0';
  a.active         = active != 0;
  *out             = a;
  return true;
}

bool dispParseAlarmDesc(const char *line, DispAlarmDesc *out)
{
  static const char kPrefix[] = "CTRL,ALM_DESC,";
  if (line == nullptr || out == nullptr || strncmp(line, kPrefix, sizeof(kPrefix) - 1) != 0) {
    return false;
  }
  const char *p       = line + sizeof(kPrefix) - 1;
  const char *c_id    = strchr(p, ',');
  const char *c_title = c_id != nullptr ? strchr(c_id + 1, ',') : nullptr;
  if (c_title == nullptr) {
    return false;
  }
  const Field f_id    = {p, static_cast<size_t>(c_id - p)};
  const Field f_title = {c_id + 1, static_cast<size_t>(c_title - c_id - 1)};
  const Field f_desc  = {c_title + 1, strlen(c_title + 1)};
  DispAlarmDesc d     = {};
  if (!parseInt(f_id, ALARM_NONE, ALARM_COUNT - 1, &d.id) || f_title.n > ALARM_TITLE_MAX_CHARS ||
      f_desc.n > ALARM_DESC_MAX_CHARS || !printable(f_title) || !printable(f_desc)) {
    return false;
  }
  memcpy(d.title, f_title.p, f_title.n);
  memcpy(d.desc, f_desc.p, f_desc.n);
  *out = d;
  return true;
}

bool dispParseAlarmHistory(const char *line, DispAlarmHistory *out)
{
  // Eight fields per entry, after the count. The title holds no comma
  // (alarm_text.h), so a plain split works.
  constexpr int kPerEntry = 8;
  constexpr int kMax      = 1 + kPerEntry * ALARM_HISTORY_CAPACITY;
  Field f[kMax];
  const int n = splitFields(line, "CTRL,ALM_HISTORY,", f, kMax);
  int count   = 0;
  if (out == nullptr || n < 1 || !parseInt(f[0], 0, ALARM_HISTORY_CAPACITY, &count) ||
      n != 1 + kPerEntry * count) {
    return false;
  }
  DispAlarmHistory h = {};
  for (int i = 0; i < count; ++i) {
    const Field *e     = &f[1 + kPerEntry * i];
    DispHistoryEntry &r = h.entries[i];
    int resolved       = 0;
    if (!parseInt(e[0], ALARM_NONE + 1, ALARM_COUNT - 1, &r.id) ||
        !parseInt(e[1], ALARM_PRIORITY_LOW, ALARM_PRIORITY_HIGH, &r.priority) ||
        !parseInt(e[2], 0, 1, &resolved) || !parseU32(e[3], &r.raised_epoch) ||
        !parseU32(e[4], &r.cleared_epoch) || !parseInt(e[5], INT16_MIN, INT16_MAX, &r.limit_centi) ||
        !parseInt(e[6], INT16_MIN, INT16_MAX, &r.value_centi) || e[7].n > ALARM_TITLE_MAX_CHARS ||
        !printable(e[7])) {
      return false;
    }
    r.resolved = resolved != 0;
    memcpy(r.title, e[7].p, e[7].n);
    r.title[e[7].n] = '\0';
  }
  h.count = count;
  *out    = h;
  return true;
}

size_t dispLineTag(const char *line, char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return 0;
  }
  if (line == nullptr) {
    out[0] = '\0';
    return 0;
  }
  // "CTRL," and the name, up to the next comma: never a field, since the
  // fields of some lines carry personal data (a baby's name).
  size_t i   = 0;
  int commas = 0;
  for (; line[i] != '\0' && i + 1 < len; i++) {
    const char c = line[i];
    if (c == ',' && ++commas == 2) {
      break;
    }
    // Printable and free of what would break the JSON it may be shown in.
    out[i] = (c >= 0x20 && c < 0x7F && c != '"' && c != '\\') ? c : '?';
  }
  out[i] = '\0';
  return i;
}
