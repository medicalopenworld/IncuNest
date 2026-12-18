#include "crash_report.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace {

// Lines of periodic traffic that say nothing about a crash (the first
// Crash_log of the current firmware in ThingsBoard was only those). On the
// DC motherBoard: the memory line printed every few seconds while idle.
bool isNoise(const char *line, size_t n)
{
  static const char *const kNoise[] = {"MEM: idle:"};
  for (const char *k : kNoise) {
    const size_t kl = strlen(k);
    for (size_t i = 0; i + kl <= n; i++) {
      if (memcmp(line + i, k, kl) == 0) {
        return true;
      }
    }
  }
  return false;
}

// Appends line[0..n) cleaned to out; returns the new length.
size_t appendClean(const char *line, size_t n, char *out, size_t pos, size_t len)
{
  for (size_t i = 0; i < n && pos + 1 < len; i++) {
    const unsigned char c = static_cast<unsigned char>(line[i]);
    if (c == 0x1B) { // colour code: ESC [ ... m
      while (i < n && line[i] != 'm') {
        i++;
      }
      continue;
    }
    if (c == '"' || c == '\\' || c < 0x20 || c > 0x7E) {
      continue;
    }
    out[pos++] = static_cast<char>(c);
  }
  out[pos] = '\0';
  return pos;
}

size_t cleanLength(const char *line, size_t n)
{
  char tmp[kCrashTailMax];
  return appendClean(line, n, tmp, 0, sizeof(tmp));
}

// Start of the usable text: after the first line if it is cut.
size_t firstUsable(const char *text, size_t n, bool cut_first)
{
  if (!cut_first) {
    return 0;
  }
  size_t i = 0;
  while (i < n && text[i] != '\n') {
    i++;
  }
  return (i < n) ? i + 1 : n;
}

} // namespace

size_t crashTail(const char *text, size_t n, bool cut_first, char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return 0;
  }
  out[0] = '\0';
  if (text == nullptr || n == 0) {
    return 0;
  }
  const size_t begin = firstUsable(text, n, cut_first);
  // From the newest line back, keep what fits.
  constexpr size_t kMaxLines = 24;
  size_t starts[kMaxLines];
  size_t ends[kMaxLines];
  size_t kept   = 0;
  size_t lines  = 0;
  size_t budget = 0;
  size_t i      = n;
  while (i > begin && kept < kMaxLines) {
    while (i > begin && (text[i - 1] == '\n' || text[i - 1] == '\r')) {
      i--;
    }
    if (i == begin) {
      break;
    }
    const size_t end = i;
    while (i > begin && text[i - 1] != '\n' && text[i - 1] != '\r') {
      i--;
    }
    lines++;
    if (isNoise(text + i, end - i)) {
      continue;
    }
    const size_t cl = cleanLength(text + i, end - i);
    if (cl == 0) {
      continue;
    }
    if (budget + cl + 3 >= len) {
      if (kept == 0) {
        // The newest line alone is longer than out: its beginning, cut
        // below, rather than a tail that says there was nothing unusual.
        starts[0] = i;
        ends[0]   = end;
        kept      = 1;
      }
      break;
    }
    starts[kept] = i;
    ends[kept]   = end;
    kept++;
    budget += cl + 3;
  }
  size_t pos = 0;
  for (size_t k = kept; k > 0; k--) {
    pos = appendClean(text + starts[k - 1], ends[k - 1] - starts[k - 1], out, pos, len);
    if (k > 1 && pos + 3 < len) {
      memcpy(out + pos, " | ", 3);
      pos += 3;
      out[pos] = '\0';
    }
  }
  if (pos == 0 && lines > 0) {
    const int w = snprintf(out, len, "(nothing unusual: %u lines, all periodic traffic)", static_cast<unsigned>(lines));
    pos         = (w > 0 && static_cast<size_t>(w) < len) ? static_cast<size_t>(w) : 0;
  }
  return pos;
}

size_t crashFullLog(const char *text, size_t n, bool cut_first, char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return 0;
  }
  out[0] = '\0';
  if (text == nullptr || n == 0) {
    return 0;
  }
  // The whole text cleaned, lines joined by " | " (at most 3 bytes a byte).
  const size_t cap = 3 * n + 1;
  char *all        = static_cast<char *>(malloc(cap));
  if (all == nullptr) {
    return 0;
  }
  size_t pos = 0;
  size_t i   = firstUsable(text, n, cut_first);
  while (i < n) {
    size_t end = i;
    while (end < n && text[end] != '\n' && text[end] != '\r') {
      end++;
    }
    const size_t before = pos;
    pos = appendClean(text + i, end - i, all, pos, cap);
    i   = end;
    while (i < n && (text[i] == '\n' || text[i] == '\r')) {
      i++;
    }
    if (pos > before && i < n) {
      memcpy(all + pos, " | ", 3);
      pos += 3;
      all[pos] = '\0';
    }
  }
  // Too long: its newest part, from the first line that starts in it.
  size_t from = 0;
  if (pos >= len) {
    from = pos - (len - 1);
    const char *sep = strstr(all + from, " | ");
    if (sep != nullptr) {
      from = static_cast<size_t>(sep - all) + 3;
    }
  }
  const size_t out_len = pos - from;
  memcpy(out, all + from, out_len);
  out[out_len] = '\0';
  free(all);
  return out_len;
}

size_t crashTelemetryJson(const char *reason, uint32_t reboots, const char *tail, const char *task,
                          const char *bt, const char *full, char *out, size_t len)
{
  if (out == nullptr || len == 0 || reason == nullptr) {
    return 0;
  }
  const char *t  = (tail != nullptr) ? tail : "";
  const char *tk = (task != nullptr) ? task : "";
  const char *b  = (bt != nullptr) ? bt : "";
  int w;
  if (full != nullptr && full[0] != '\0') {
    w = snprintf(out, len,
                 "{\"Crash_reason\":\"%s\",\"Crash_reboots\":%lu,\"Crash_log\":\"%s\",\"Crash_task\":\"%s\","
                 "\"Crash_bt\":\"%s\",\"Crash_log_full\":\"%s\"}",
                 reason, static_cast<unsigned long>(reboots), t, tk, b, full);
  } else {
    w = snprintf(out, len,
                 "{\"Crash_reason\":\"%s\",\"Crash_reboots\":%lu,\"Crash_log\":\"%s\",\"Crash_task\":\"%s\","
                 "\"Crash_bt\":\"%s\"}",
                 reason, static_cast<unsigned long>(reboots), t, tk, b);
  }
  return (w > 0 && static_cast<size_t>(w) < len) ? static_cast<size_t>(w) : 0;
}
