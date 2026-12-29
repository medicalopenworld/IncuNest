#include "hmi_alarms.h"

#include <cstdio>
#include <cstring>

#include "alarm_policy.h"
#include "alarm_text.h"

namespace {

// Reads a decimal number of at most 3 digits at *p and moves *p past it.
bool number(const char **p, int *out)
{
  const char *s = *p;
  int value     = 0;
  int digits    = 0;
  while (*s >= '0' && *s <= '9') {
    if (++digits > 3) {
      return false;
    }
    value = value * 10 + (*s - '0');
    ++s;
  }
  if (digits == 0) {
    return false;
  }
  *p   = s;
  *out = value;
  return true;
}

// The fields after `prefix`, if the line starts with it; nullptr otherwise.
const char *after(const char *line, const char *prefix)
{
  const size_t n = strlen(prefix);
  return (line != nullptr && strncmp(line, prefix, n) == 0) ? line + n : nullptr;
}

size_t fits(int n, size_t len)
{
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}

} // namespace

bool hmiParseAlmSilence(const char *line, AlarmId *id, bool *on)
{
  const char *p = after(line, "HMI,ALM_SILENCE,");
  int a = 0, b = 0;
  if (p == nullptr || !number(&p, &a) || *p++ != ',' || !number(&p, &b) || *p != '\0') {
    return false;
  }
  if (a <= ALARM_NONE || a >= ALARM_COUNT || b > 1) {
    return false;
  }
  *id = static_cast<AlarmId>(a);
  *on = (b == 1);
  return true;
}

bool hmiParseAlmReset(const char *line, AlarmId *id)
{
  // One alarm, named (finding PRB-135): a line cut short after its name, or
  // with id 0, reset every latched alarm at once.
  const char *p = after(line, "HMI,ALM_RESET,");
  int a = 0;
  if (p == nullptr || !number(&p, &a) || *p != '\0' || a <= ALARM_NONE || a >= ALARM_COUNT) {
    return false;
  }
  *id = static_cast<AlarmId>(a);
  return true;
}

bool hmiParseAlmDescReq(const char *line, AlarmId *id)
{
  const char *p = after(line, "HMI,ALM_DESC_REQ,");
  int a = 0;
  if (p == nullptr || !number(&p, &a) || *p != '\0' || a >= ALARM_COUNT) {
    return false;
  }
  *id = static_cast<AlarmId>(a);
  return true;
}

bool hmiIsAlmTest(const char *line)
{
  return line != nullptr && strcmp(line, "HMI,ALM_TEST") == 0;
}

bool hmiIsAlmHistoryReq(const char *line)
{
  return line != nullptr && strcmp(line, "HMI,ALM_HISTORY_REQ") == 0;
}

size_t hmiFormatAlarm(char *buf, size_t len, AlarmId id, bool active, Language lang)
{
  // The priority mark goes in front of the title here, not in the translated
  // texts: 60601-1-8 6.3.2.2.2 asks the 1 m visual signal to tell the
  // condition AND its priority. The title is cut at the size of its field even
  // with the mark in front, or the display would drop the whole line.
  char titled[ALARM_TITLE_MAX_CHARS + 1];
  snprintf(titled, sizeof(titled), "%s %s", alarm_priority_mark(id), alarm_title_text(id, lang));
  return fits(snprintf(buf, len, "CTRL,ALM,%d,%.*s,%.*s,%d,%d\n", static_cast<int>(id),
                       ALARM_TITLE_MAX_CHARS, titled, ALARM_DESC_MAX_CHARS,
                       alarm_action_text(id, lang), active ? 1 : 0,
                       static_cast<int>(alarm_priority(id))),
              len);
}

size_t hmiFormatAlarmDesc(char *buf, size_t len, AlarmId id, Language lang)
{
  return fits(snprintf(buf, len, "CTRL,ALM_DESC,%u,%.*s,%.*s\n", static_cast<unsigned>(id),
                       ALARM_TITLE_MAX_CHARS, alarm_title_text(id, lang), ALARM_DESC_MAX_CHARS,
                       alarm_action_text(id, lang)),
              len);
}

size_t hmiFormatAlarmHistory(char *buf, size_t len, const AlarmHistoryEntry *entries, size_t count,
                             Language lang)
{
  size_t off = fits(snprintf(buf, len, "CTRL,ALM_HISTORY,%u", static_cast<unsigned>(count)), len);
  if (off == 0) {
    return 0;
  }
  for (size_t i = 0; i < count; ++i) {
    const AlarmHistoryEntry &e = entries[i];
    const size_t n = fits(
        snprintf(buf + off, len - off, ",%u,%u,%u,%lu,%lu,%d,%d,%.*s", static_cast<unsigned>(e.id),
                 static_cast<unsigned>(e.priority), static_cast<unsigned>(e.resolved),
                 static_cast<unsigned long>(e.raisedEpoch),
                 static_cast<unsigned long>(e.clearedEpoch), static_cast<int>(e.limitCenti),
                 static_cast<int>(e.valueCenti), ALARM_TITLE_MAX_CHARS,
                 alarm_title_text(static_cast<AlarmId>(e.id), lang)),
        len - off);
    if (n == 0) {
      return 0;
    }
    off += n;
  }
  if (off + 1 >= len) {
    return 0;
  }
  buf[off++] = '\n';
  buf[off]   = '\0';
  return off;
}

int hmiAudioSilencedField(unsigned alarm_bitmask, bool any_silenceable)
{
  return (alarm_bitmask != 0 && !any_silenceable) ? 1 : 0;
}

int hmiSilenceLeftField(unsigned silence_left_ms)
{
  return static_cast<int>((silence_left_ms + 999u) / 1000u);
}
