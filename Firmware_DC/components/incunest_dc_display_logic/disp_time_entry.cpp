#include "disp_time_entry.h"

#include <cstdio>
#include <cstring>

namespace {

unsigned daysInMonth(int year, unsigned month)
{
  static const uint8_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (month < 1 || month > 12) {
    return 0;
  }
  const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  return (month == 2 && leap) ? 29 : kDays[month - 1];
}

unsigned two(const char *d)
{
  return static_cast<unsigned>((d[0] - '0') * 10 + (d[1] - '0'));
}

} // namespace

DispTimeCheck dispTimeEntryCheck(const char *digits, DispTimeFields *out, unsigned *day_max)
{
  if (day_max != nullptr) {
    *day_max = 0;
  }
  if (digits == nullptr || strlen(digits) != kDispTimeDigits) {
    return DispTimeCheck::Incomplete;
  }
  for (int i = 0; i < kDispTimeDigits; ++i) {
    if (digits[i] < '0' || digits[i] > '9') {
      return DispTimeCheck::Incomplete;
    }
  }
  DispTimeFields f = {};
  f.day    = two(digits);
  f.month  = two(digits + 2);
  f.year   = 2000 + static_cast<int>(two(digits + 4));
  f.hour   = two(digits + 6);
  f.minute = two(digits + 8);
  if (f.month < 1 || f.month > 12) {
    return DispTimeCheck::Month;
  }
  if (f.year < kDispTimeYearMin || f.year > kDispTimeYearMax) {
    return DispTimeCheck::Year;
  }
  const unsigned last = daysInMonth(f.year, f.month);
  if (day_max != nullptr) {
    *day_max = last;
  }
  if (f.day < 1 || f.day > last) {
    return DispTimeCheck::Day;
  }
  if (f.hour > 23) {
    return DispTimeCheck::Hour;
  }
  if (f.minute > 59) {
    return DispTimeCheck::Minute;
  }
  if (out != nullptr) {
    *out = f;
  }
  return DispTimeCheck::Ok;
}

void dispTimeEntryMask(const char *digits, char *out, size_t len)
{
  static const char kMask[] = "__/__/__ __:__";
  if (out == nullptr || len == 0) {
    return;
  }
  const size_t typed = digits != nullptr ? strlen(digits) : 0;
  size_t d = 0, o = 0;
  for (size_t i = 0; kMask[i] != '\0' && o + 1 < len; ++i) {
    if (kMask[i] == '_' && d < typed && d < static_cast<size_t>(kDispTimeDigits)) {
      out[o++] = digits[d++];
    } else {
      out[o++] = kMask[i];
    }
  }
  out[o] = '\0';
}

void DispTzChoice::stepHour(int dir)
{
  if (!chosen_) {
    chosen_   = true;
    quarters_ = 0;
    return;
  }
  const int next = quarters_ + (dir > 0 ? 4 : -4);
  if (next >= kMinQuarters && next <= kMaxQuarters) {
    quarters_ = next;
  }
}

void DispTzChoice::cycleMinutes()
{
  if (!chosen_) {
    chosen_   = true;
    quarters_ = 0;
    return;
  }
  const bool west = quarters_ < 0;
  const int mag   = west ? -quarters_ : quarters_;
  int next        = (mag / 4) * 4 + (mag % 4 + 1) % 4;
  next            = west ? -next : next;
  if (next < kMinQuarters || next > kMaxQuarters) {
    next = west ? -((mag / 4) * 4) : (mag / 4) * 4; // the end of the range has no quarters
  }
  quarters_ = next;
}

void DispTzChoice::text(char *out, size_t len) const
{
  if (out == nullptr || len == 0) {
    return;
  }
  if (!chosen_) {
    snprintf(out, len, "UTC --:--");
    return;
  }
  const int mag = quarters_ < 0 ? -quarters_ : quarters_;
  snprintf(out, len, "UTC%c%02d:%02d", quarters_ < 0 ? '-' : '+', mag / 4, (mag % 4) * 15);
}

int dispBuildSetTime(const DispTimeFields &f, int tz_quarters, char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return 0;
  }
  if (tz_quarters < DispTzChoice::kMinQuarters || tz_quarters > DispTzChoice::kMaxQuarters) {
    out[0] = '\0';
    return 0;
  }
  const int n = snprintf(out, len, "HMI,SET_TIME,%04d,%02u,%02u,%02u,%02u,%d\n", f.year, f.month, f.day,
                         f.hour, f.minute, tz_quarters);
  if (n <= 0 || static_cast<size_t>(n) >= len) {
    out[0] = '\0';
    return 0;
  }
  return n;
}

bool dispParseTimeAck(const char *line, int *result)
{
  static const char kPrefix[] = "CTRL,TIME_ACK,";
  if (line == nullptr || result == nullptr || strncmp(line, kPrefix, sizeof(kPrefix) - 1) != 0) {
    return false;
  }
  const char *p = line + sizeof(kPrefix) - 1;
  int v = 0, digits = 0;
  for (; *p >= '0' && *p <= '9'; ++p, ++digits) {
    v = v * 10 + (*p - '0');
    if (v > 255) {
      return false;
    }
  }
  if (digits == 0 || *p != '\0') {
    return false;
  }
  *result = v;
  return true;
}

bool DispTimeRequest::start(uint32_t now_ms)
{
  if (status_ == Status::Waiting) {
    return false;
  }
  status_     = Status::Waiting;
  started_ms_ = now_ms;
  return true;
}

void DispTimeRequest::onAck(int result)
{
  if (status_ == Status::Waiting) {
    status_ = result == 0 ? Status::Accepted : Status::Rejected;
  }
}

void DispTimeRequest::poll(uint32_t now_ms)
{
  if (status_ == Status::Waiting && static_cast<uint32_t>(now_ms - started_ms_) >= kTimeoutMs) {
    status_ = Status::NoAnswer;
  }
}

void DispTimeRequest::acknowledge()
{
  if (status_ != Status::Waiting) {
    status_ = Status::Idle;
  }
}
