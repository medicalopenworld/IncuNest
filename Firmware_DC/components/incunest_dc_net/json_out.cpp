#include "json_out.h"

#include <cmath>
#include <cstdio>
#include <cstring>

JsonOut::JsonOut(char *buf, size_t len) : buf_(buf), len_(len)
{
  if (buf_ == nullptr || len_ < 3) { // "{}" and its terminator
    overflow_ = true;
    if (buf_ != nullptr && len_ > 0) {
      buf_[0] = '\0';
    }
    return;
  }
  buf_[0] = '{';
  used_   = 1;
}

void JsonOut::raw(const char *s, size_t n)
{
  if (overflow_) {
    return;
  }
  // Room is kept for the closing brace and the terminator.
  if (used_ + n + 2 > len_) {
    overflow_ = true;
    return;
  }
  memcpy(buf_ + used_, s, n);
  used_ += n;
}

void JsonOut::key(const char *key)
{
  if (members_ > 0) {
    raw(",", 1);
  }
  raw("\"", 1);
  raw(key, strlen(key));
  raw("\":", 2);
  members_++;
}

void JsonOut::number(const char *k, float value, int decimals)
{
  if (finished_ || k == nullptr || !std::isfinite(value)) {
    return;
  }
  if (decimals < 0) {
    decimals = 0;
  }
  if (decimals > 6) {
    decimals = 6;
  }
  char text[32];
  const int n = snprintf(text, sizeof(text), "%.*f", decimals, static_cast<double>(value));
  if (n <= 0 || static_cast<size_t>(n) >= sizeof(text)) {
    overflow_ = true; // a float too large to print: not a measurement
    return;
  }
  key(k);
  raw(text, static_cast<size_t>(n));
}

void JsonOut::integer(const char *k, long value)
{
  if (finished_ || k == nullptr) {
    return;
  }
  char text[24];
  const int n = snprintf(text, sizeof(text), "%ld", value);
  key(k);
  raw(text, static_cast<size_t>(n));
}

void JsonOut::boolean(const char *k, bool value)
{
  if (finished_ || k == nullptr) {
    return;
  }
  key(k);
  if (value) {
    raw("true", 4);
  } else {
    raw("false", 5);
  }
}

void JsonOut::text(const char *k, const char *value)
{
  if (finished_ || k == nullptr || value == nullptr) {
    return;
  }
  key(k);
  raw("\"", 1);
  for (const char *p = value; *p != '\0' && !overflow_; p++) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c == '"' || c == '\\') {
      const char esc[2] = {'\\', static_cast<char>(c)};
      raw(esc, 2);
    } else if (c < 0x20) {
      char esc[8];
      const int n = snprintf(esc, sizeof(esc), "\\u%04x", c);
      raw(esc, static_cast<size_t>(n));
    } else {
      raw(p, 1);
    }
  }
  raw("\"", 1);
}

size_t JsonOut::finish()
{
  if (finished_) {
    return overflow_ ? 0 : used_;
  }
  finished_ = true;
  if (overflow_) {
    if (buf_ != nullptr && len_ > 0) {
      buf_[0] = '\0';
    }
    return 0;
  }
  buf_[used_++] = '}';
  buf_[used_]   = '\0';
  return used_;
}
