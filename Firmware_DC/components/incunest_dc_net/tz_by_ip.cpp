#include "tz_by_ip.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

namespace {

// The integer after "key": in a flat JSON object. Enough for the answer of
// the service: the keys are unique and the values plain numbers.
bool jsonInt(const char *json, const char *key, long *out)
{
  char pattern[40];
  const size_t n = strlen(key);
  if (n + 3 > sizeof(pattern)) {
    return false;
  }
  pattern[0] = '"';
  memcpy(pattern + 1, key, n);
  pattern[n + 1] = '"';
  pattern[n + 2] = '\0';
  const char *p = strstr(json, pattern);
  if (p == nullptr) {
    return false;
  }
  p += n + 2;
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
    ++p;
  }
  if (*p != ':') {
    return false;
  }
  ++p;
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
    ++p;
  }
  if (!(*p == '-' || *p == '+' || isdigit(static_cast<unsigned char>(*p)))) {
    return false; // null, a string...
  }
  char *end  = nullptr;
  const long v = strtol(p, &end, 10);
  if (end == p) {
    return false; // no digits
  }
  // The number must end where JSON says it ends: a body cut in the middle of
  // a number ("-3600" of "-36000") would otherwise give a wrong offset that
  // looks right. "." and "e" are not whole numbers.
  if (!(*end == ',' || *end == '}' || *end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')) {
    return false;
  }
  *out = v;
  return true;
}

} // namespace

bool tzParseWorldTimeOffset(const char *json, int *out_quarters)
{
  if (json == nullptr || out_quarters == nullptr) {
    return false;
  }
  long raw = 0;
  long dst = 0;
  if (!jsonInt(json, "raw_offset", &raw) || !jsonInt(json, "dst_offset", &dst)) {
    return false;
  }
  // Each part within a day before they are added: no overflow from a value
  // that strtol clamped, whatever the service sends.
  const long kDay = 86400L;
  if (raw < -kDay || raw > kDay || dst < -kDay || dst > kDay) {
    return false;
  }
  const long total = raw + dst;
  if (total % 900 != 0 || total < -12L * 3600 || total > 14L * 3600) {
    return false;
  }
  *out_quarters = static_cast<int>(total / 900);
  return true;
}

bool TzPoll::due(bool link_up, uint32_t now_ms)
{
  if (!link_up) {
    return false;
  }
  if (asked_) {
    const uint32_t wait = resolved_ ? kRefreshMs : kRetryMs;
    if (static_cast<uint32_t>(now_ms - last_) < wait) {
      return false;
    }
  }
  asked_ = true;
  last_  = now_ms;
  return true;
}

void TzPoll::result(bool ok)
{
  if (ok) {
    resolved_ = true;
  }
}
