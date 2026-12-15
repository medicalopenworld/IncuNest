#include "disp_profile.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "civil_time.h"

namespace {

struct Field {
  const char *p;
  size_t n;
};

// The longest reply: PROFILE_HISTORY, 3 + 12 x 10 fields.
constexpr int kMaxFields = 3 + 12 * kDispBabyHistoryPage;

// What follows `prefix`, split at commas. -1 when the prefix is not there or
// there are more than max fields.
int split(const char *line, const char *prefix, Field *f, int max)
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
    if (n == max) {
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

// Digits only, nothing else, within [0, max].
bool readU(const Field &f, unsigned long max, unsigned long *out)
{
  if (f.n == 0 || f.n > 10) {
    return false;
  }
  char buf[12];
  memcpy(buf, f.p, f.n);
  buf[f.n] = '\0';
  for (const char *c = buf; *c != '\0'; ++c) {
    if (*c < '0' || *c > '9') {
      return false;
    }
  }
  errno                  = 0;
  const unsigned long v  = strtoul(buf, nullptr, 10);
  if (errno != 0 || v > max) {
    return false;
  }
  *out = v;
  return true;
}

template <typename T> bool readT(const Field &f, unsigned long max, T *out)
{
  unsigned long v = 0;
  if (!readU(f, max, &v)) {
    return false;
  }
  *out = static_cast<T>(v);
  return true;
}

// A name as the board stores it: 1..23 bytes, anything but a comma (the
// split already took those) or a control character.
bool readName(const Field &f, char *out)
{
  if (f.n == 0 || f.n >= kDispBabyNameLen) {
    return false;
  }
  for (size_t i = 0; i < f.n; ++i) {
    if (static_cast<unsigned char>(f.p[i]) < 0x20) {
      return false;
    }
  }
  memcpy(out, f.p, f.n);
  out[f.n] = '\0';
  return true;
}

// A temperature as the board writes it with "%.1f": an optional '-', one to
// three digits, a point and one digit. In tenths of a degree.
bool readTenths(const Field &f, int *out)
{
  size_t i       = 0;
  const bool neg = f.n > 0 && f.p[0] == '-';
  if (neg) {
    i = 1;
  }
  int whole     = 0;
  size_t digits = 0;
  for (; i < f.n && f.p[i] >= '0' && f.p[i] <= '9'; ++i, ++digits) {
    whole = whole * 10 + (f.p[i] - '0');
  }
  if (digits == 0 || digits > 3 || i + 2 != f.n || f.p[i] != '.' || f.p[i + 1] < '0' ||
      f.p[i + 1] > '9') {
    return false;
  }
  const int v = whole * 10 + (f.p[i + 1] - '0');
  *out        = neg ? -v : v;
  return true;
}

constexpr unsigned long kU16 = 0xFFFFu;
constexpr unsigned long kU32 = 0xFFFFFFFFu;

int finish(int n, size_t len)
{
  return (n > 0 && static_cast<size_t>(n) < len) ? n : 0;
}

} // namespace

bool dispParseProfileList(const char *line, DispProfileList *out)
{
  static Field f[kMaxFields];
  const int nf = split(line, "CTRL,PROFILE_LIST,", f, kMaxFields);
  unsigned long n = 0;
  if (nf < 1 || !readU(f[0], kDispBabyActiveMax, &n) || nf != 1 + 8 * static_cast<int>(n)) {
    return false;
  }
  DispProfileList r{};
  r.n = static_cast<uint8_t>(n);
  for (unsigned long i = 0; i < n; ++i) {
    const Field *g    = &f[1 + 8 * i];
    DispBabyActive &b = r.b[i];
    if (!readT(g[0], kU32, &b.seq) || b.seq == 0 || !readName(g[1], b.name) ||
        !readT(g[2], 0xFFu, &b.gest_weeks) || !readT(g[3], kU16, &b.weight_g) ||
        !readT(g[4], kU16, &b.kangaroo) || !readT(g[5], kU32, &b.photo_min) ||
        !readT(g[6], kU32, &b.thermo_min) || !readT(g[7], kU32, &b.hum_min)) {
      return false;
    }
  }
  *out = r;
  return true;
}

bool dispParseProfileAck(const char *line, uint32_t *seq)
{
  Field f[2];
  return split(line, "CTRL,PROFILE_ACK,", f, 2) == 1 && readT(f[0], kU32, seq);
}

bool dispParseProfileRange(const char *line, DispProfileRange *out)
{
  Field f[8];
  DispProfileRange r{};
  unsigned long known = 0, est = 0;
  if (split(line, "CTRL,PROFILE_RANGE,", f, 8) != 7 || !readT(f[0], kU32, &r.seq) ||
      !readU(f[1], 1, &known) || !readT(f[2], kU16, &r.age_days) ||
      !readTenths(f[3], &r.lo_tenths) || !readTenths(f[4], &r.hi_tenths) ||
      !readTenths(f[5], &r.mid_tenths) || !readU(f[6], 1, &est)) {
    return false;
  }
  r.age_known = known != 0;
  r.estimated = est != 0;
  *out        = r;
  return true;
}

bool dispParseProfileHistory(const char *line, DispProfileHistory *out)
{
  static Field f[kMaxFields];
  const int nf = split(line, "CTRL,PROFILE_HISTORY,", f, kMaxFields);
  unsigned long n = 0;
  if (nf < 3 || !readU(f[2], kDispBabyHistoryPage, &n) || nf != 3 + 12 * static_cast<int>(n)) {
    return false;
  }
  static DispProfileHistory r;
  r = DispProfileHistory{};
  if (!readT(f[0], kU32, &r.page) || !readT(f[1], kU32, &r.total)) {
    return false;
  }
  r.n = static_cast<uint8_t>(n);
  for (unsigned long i = 0; i < n; ++i) {
    const Field *g      = &f[3 + 12 * i];
    DispBabyArchived &b = r.b[i];
    if (!readT(g[0], kU32, &b.seq) || !readName(g[1], b.name) ||
        !readT(g[2], 0xFFu, &b.gest_weeks) || !readT(g[3], kU16, &b.last_weight_g) ||
        !readT(g[4], kU32, &b.admission_epoch) || !readT(g[5], kU32, &b.discharge_epoch) ||
        !readT(g[6], kDispOutcomeTransferred, &b.outcome) ||
        !readT(g[7], kDispCauseMax, &b.cause) || !readT(g[8], kU16, &b.kangaroo) ||
        !readT(g[9], kU32, &b.photo_min) || !readT(g[10], kU32, &b.thermo_min) ||
        !readT(g[11], kU32, &b.hum_min)) {
      return false;
    }
  }
  *out = r;
  return true;
}

bool dispParseWeightHistory(const char *line, DispWeightHistory *out)
{
  static Field f[2 + 2 * kDispWeightPointsMax];
  const int nf = split(line, "CTRL,WEIGHT_HISTORY,", f, 2 + 2 * kDispWeightPointsMax);
  unsigned long n = 0;
  if (nf < 2 || !readU(f[1], kDispWeightPointsMax, &n) || nf != 2 + 2 * static_cast<int>(n)) {
    return false;
  }
  static DispWeightHistory r;
  r = DispWeightHistory{};
  if (!readT(f[0], kU32, &r.seq)) {
    return false;
  }
  r.n = static_cast<uint8_t>(n);
  for (unsigned long i = 0; i < n; ++i) {
    if (!readT(f[2 + 2 * i], kU16, &r.p[i].day) || !readT(f[3 + 2 * i], kU16, &r.p[i].grams)) {
      return false;
    }
  }
  *out = r;
  return true;
}

int dispBuildProfileListReq(char *buf, size_t len)
{
  return finish(snprintf(buf, len, "HMI,PROFILE_LIST_REQ"), len);
}

int dispBuildProfileNew(char *buf, size_t len, const char *name, unsigned gest_weeks)
{
  char clean[kDispBabyNameLen];
  if (!dispReadBabyName(name, clean, sizeof(clean)) || gest_weeks > 255) {
    return 0;
  }
  return finish(snprintf(buf, len, "HMI,PROFILE_NEW,%s,%u", clean, gest_weeks), len);
}

int dispBuildProfileSex(char *buf, size_t len, uint32_t seq, uint8_t sex)
{
  if (seq == 0 || sex > kDispSexGirl) {
    return 0;
  }
  return finish(snprintf(buf, len, "HMI,PROFILE_SEX,%lu,%u", static_cast<unsigned long>(seq),
                         static_cast<unsigned>(sex)),
                len);
}

int dispBuildProfileSelect(char *buf, size_t len, uint32_t seq)
{
  return finish(snprintf(buf, len, "HMI,PROFILE_SELECT,%lu", static_cast<unsigned long>(seq)), len);
}

int dispBuildProfileWeight(char *buf, size_t len, uint32_t seq, unsigned grams)
{
  if (seq == 0 || grams > 0xFFFFu) {
    return 0;
  }
  if (grams == 0) {
    return finish(
        snprintf(buf, len, "HMI,PROFILE_WEIGHT,%lu,SKIP", static_cast<unsigned long>(seq)), len);
  }
  return finish(snprintf(buf, len, "HMI,PROFILE_WEIGHT,%lu,%u", static_cast<unsigned long>(seq),
                         grams),
                len);
}

int dispBuildProfileAgeManual(char *buf, size_t len, uint32_t seq, unsigned days)
{
  if (seq == 0 || days > kDispAgeDaysMax) {
    return 0;
  }
  return finish(snprintf(buf, len, "HMI,PROFILE_AGE_MANUAL,%lu,%u", static_cast<unsigned long>(seq),
                         days),
                len);
}

int dispBuildProfileKangaroo(char *buf, size_t len, uint32_t seq)
{
  if (seq == 0) {
    return 0;
  }
  return finish(snprintf(buf, len, "HMI,PROFILE_KANGAROO,%lu", static_cast<unsigned long>(seq)),
                len);
}

int dispBuildProfileDischarge(char *buf, size_t len, uint32_t seq, uint8_t outcome, uint8_t cause)
{
  if (seq == 0 || outcome > kDispOutcomeTransferred || cause > kDispCauseMax) {
    return 0;
  }
  if (outcome != kDispOutcomeDeceased) {
    cause = 0;
  }
  return finish(snprintf(buf, len, "HMI,PROFILE_DISCHARGE,%lu,%u,%u",
                         static_cast<unsigned long>(seq), static_cast<unsigned>(outcome),
                         static_cast<unsigned>(cause)),
                len);
}

int dispBuildProfileHistoryReq(char *buf, size_t len, uint32_t page)
{
  return finish(
      snprintf(buf, len, "HMI,PROFILE_HISTORY_REQ,%lu", static_cast<unsigned long>(page)), len);
}

int dispBuildWeightHistoryReq(char *buf, size_t len, uint32_t seq)
{
  if (seq == 0) {
    return 0;
  }
  return finish(snprintf(buf, len, "HMI,WEIGHT_HISTORY_REQ,%lu", static_cast<unsigned long>(seq)),
                len);
}

bool dispReadBabyName(const char *text, char *out, size_t len)
{
  if (text == nullptr || out == nullptr || len == 0) {
    return false;
  }
  out[0] = '\0';
  while (*text == ' ') {
    ++text;
  }
  size_t n = strlen(text);
  while (n > 0 && text[n - 1] == ' ') {
    --n;
  }
  if (n == 0) {
    return false;
  }
  for (size_t i = 0; i < n; ++i) {
    if (!((text[i] >= 'A' && text[i] <= 'Z') || text[i] == ' ')) {
      return false;
    }
  }
  if (n > len - 1) {
    n = len - 1;
  }
  if (n > kDispBabyNameLen - 1) {
    n = kDispBabyNameLen - 1;
  }
  while (n > 0 && text[n - 1] == ' ') { // the cut may end on a space
    --n;
  }
  memcpy(out, text, n);
  out[n] = '\0';
  return true;
}

bool dispReadNumber(const char *text, unsigned lo, unsigned hi, unsigned *out)
{
  if (text == nullptr || out == nullptr || text[0] == '\0') {
    return false;
  }
  unsigned v = 0;
  for (const char *c = text; *c != '\0'; ++c) {
    if (*c < '0' || *c > '9') {
      return false;
    }
    v = v * 10u + static_cast<unsigned>(*c - '0');
    if (v > 99999u) {
      return false;
    }
  }
  if (v < lo || v > hi) {
    return false;
  }
  *out = v;
  return true;
}

void dispFmtMinutes(uint32_t minutes, char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return;
  }
  const unsigned long h = minutes / 60u, m = minutes % 60u;
  if (minutes < 60u) {
    snprintf(out, len, "%lum", m);
  } else if (m == 0) {
    snprintf(out, len, "%luh", h);
  } else {
    snprintf(out, len, "%luh %lum", h, m);
  }
}

void dispFmtDate(uint32_t epoch, int32_t offset_s, char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return;
  }
  if (epoch == 0) {
    snprintf(out, len, "--");
    return;
  }
  const int64_t local = static_cast<int64_t>(epoch) + offset_s;
  if (local <= 0 || local > 0xFFFFFFFFll) {
    snprintf(out, len, "--");
    return;
  }
  int y = 0;
  unsigned mo = 0, d = 0, h = 0, mi = 0, s = 0, wd = 0;
  civil_from_unix_utc(static_cast<uint32_t>(local), &y, &mo, &d, &h, &mi, &s, &wd);
  snprintf(out, len, "%04d-%02u-%02u", y, mo, d);
}

bool dispWeightAxes(const DispWeightHistory &h, DispWeightAxes *out)
{
  if (h.n == 0 || out == nullptr) {
    return false;
  }
  unsigned w_min = 0xFFFFu, w_max = 0, d_max = 0;
  for (int i = 0; i < h.n; ++i) {
    w_min = h.p[i].grams < w_min ? h.p[i].grams : w_min;
    w_max = h.p[i].grams > w_max ? h.p[i].grams : w_max;
    d_max = h.p[i].day > d_max ? h.p[i].day : d_max;
  }
  DispWeightAxes a{};
  a.y_min  = static_cast<int>(((w_min > 100 ? w_min - 100 : 0) / 100) * 100);
  a.y_max  = static_cast<int>(((w_max + 199) / 100) * 100);
  a.by_day = d_max > 0;
  a.x_max  = a.by_day ? static_cast<int>(d_max) : h.n - 1;
  if (a.x_max < 1) {
    a.x_max = 1; // one point: 0..0 cannot be drawn
  }
  a.x_ticks = a.x_max + 1;
  a.x_ticks = a.x_ticks > 5 ? 5 : a.x_ticks;
  a.x_ticks = a.x_ticks < 2 ? 2 : a.x_ticks;
  *out      = a;
  return true;
}
