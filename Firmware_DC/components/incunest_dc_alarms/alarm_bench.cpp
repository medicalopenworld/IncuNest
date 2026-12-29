#include "alarm_bench.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace {

constexpr size_t kWordMax = 24;

struct ChannelName {
  const char *name;
  SimChannel channel;
  bool can_fail;
  float min;
  float max;
};

// Limits are those of a plausible bench value, not clinical ones: they only
// keep a typing mistake (air=415) from being taken.
const ChannelName kChannels[] = {
    {"air", SimChannel::Air, true, -20.0f, 80.0f},
    {"skin", SimChannel::Skin, true, -20.0f, 80.0f},
    {"hum", SimChannel::Humidity, false, 0.0f, 100.0f},
    {"volt", SimChannel::Voltage, false, 0.0f, 30.0f},
    {"mains", SimChannel::Mains, true, 0.0f, 1.0f},
    {"hmon", SimChannel::HeaterMonitor, true, 1.0f, 1.0f},
};

// The whole of `s` as a number. No "nan", "inf", hexadecimal or trailing text.
bool number(const char *s, float *out)
{
  if (*s == '\0') {
    return false;
  }
  for (const char *p = s; *p != '\0'; ++p) {
    const bool ok = (*p >= '0' && *p <= '9') || *p == '.' || ((*p == '-' || *p == '+') && p == s);
    if (!ok) {
      return false;
    }
  }
  char *end = nullptr;
  const float v = strtof(s, &end);
  if (end == s || *end != '\0' || !std::isfinite(v)) {
    return false;
  }
  *out = v;
  return true;
}

bool whole(const char *s, long min, long max, long *out)
{
  if (*s == '\0') {
    return false;
  }
  for (const char *p = s; *p != '\0'; ++p) {
    if (*p < '0' || *p > '9') {
      return false;
    }
  }
  if (strlen(s) > 6) {
    return false;
  }
  const long v = strtol(s, nullptr, 10);
  if (v < min || v > max) {
    return false;
  }
  *out = v;
  return true;
}

bool parseWord(const char *word, AlarmBenchCommand *cmd, uint32_t *last_ms, bool *is_duration)
{
  *is_duration = false;
  *cmd         = {};
  if (strcmp(word, "clear") == 0) {
    cmd->kind = AlarmBenchCommand::Kind::ClearSim;
    return true;
  }
  const char *eq = strchr(word, '=');
  if (eq == nullptr || eq == word) {
    return false;
  }
  const size_t key_len = static_cast<size_t>(eq - word);
  const char *arg      = eq + 1;
  const auto key       = [&](const char *name) {
    return strlen(name) == key_len && strncmp(word, name, key_len) == 0;
  };

  long n = 0;
  if (key("for")) {
    if (!whole(arg, 1, static_cast<long>(kSimMaxMs / 1000u), &n)) {
      return false;
    }
    *last_ms     = static_cast<uint32_t>(n) * 1000u;
    *is_duration = true;
    return true;
  }
  if (key("force")) {
    if (!whole(arg, ALARM_NONE + 1, ALARM_COUNT - 1, &n)) {
      return false;
    }
    cmd->kind = AlarmBenchCommand::Kind::Force;
    cmd->id   = static_cast<AlarmId>(n);
    return true;
  }
  if (key("release")) {
    if (strcmp(arg, "all") == 0) {
      cmd->kind = AlarmBenchCommand::Kind::ReleaseAll;
      return true;
    }
    if (!whole(arg, ALARM_NONE + 1, ALARM_COUNT - 1, &n)) {
      return false;
    }
    cmd->kind = AlarmBenchCommand::Kind::Release;
    cmd->id   = static_cast<AlarmId>(n);
    return true;
  }
  if (key("window")) {
    if (!whole(arg, 0, static_cast<long>(kAlarmStabilizationMin), &n)) {
      return false;
    }
    cmd->kind    = AlarmBenchCommand::Kind::Window;
    cmd->minutes = static_cast<uint16_t>(n);
    return true;
  }
  for (const ChannelName &c : kChannels) {
    if (!key(c.name)) {
      continue;
    }
    cmd->kind    = AlarmBenchCommand::Kind::Sim;
    cmd->channel = c.channel;
    if (strcmp(arg, "real") == 0) {
      cmd->mode = SimMode::Real;
      return true;
    }
    if (strcmp(arg, "fail") == 0) {
      cmd->mode = SimMode::Fail;
      return c.can_fail;
    }
    float v = 0.0f;
    if (!number(arg, &v) || v < c.min || v > c.max) {
      return false;
    }
    cmd->mode  = SimMode::Value;
    cmd->value = v;
    return true;
  }
  return false;
}

} // namespace

bool alarmBenchParse(const char *text, AlarmBenchCommand *out, int max, int *count)
{
  *count           = 0;
  int n            = 0;
  uint32_t last_ms = kSimDefaultMs;
  const char *p    = text;
  for (;;) {
    while (*p == ' ') {
      ++p;
    }
    if (*p == '\0') {
      break;
    }
    char word[kWordMax];
    size_t len = 0;
    while (*p != '\0' && *p != ' ') {
      if (len >= sizeof(word) - 1) {
        return false;
      }
      word[len++] = *p++;
    }
    word[len] = '\0';

    AlarmBenchCommand cmd;
    bool is_duration = false;
    if (!parseWord(word, &cmd, &last_ms, &is_duration)) {
      return false;
    }
    if (is_duration) {
      continue;
    }
    if (n >= max) {
      return false;
    }
    out[n++] = cmd;
  }
  if (n == 0) {
    return false;
  }
  // `for=` counts for every made-up measurement of the text, wherever it is.
  for (int i = 0; i < n; ++i) {
    out[i].last_ms = last_ms;
  }
  *count = n;
  return true;
}

void AlarmSim::set(SimChannel channel, SimMode mode, float value, uint32_t now_ms, uint32_t last_ms)
{
  Slot &s = slots_[static_cast<int>(channel)];
  if (last_ms == 0 || last_ms > kSimMaxMs) {
    last_ms = kSimMaxMs;
  }
  // A failure that is asked for again keeps counting from where it began.
  const bool same_failure = (mode == SimMode::Fail && s.mode == SimMode::Fail);
  // A sensor that fails keeps its last good reading (finding PRB-87): after a
  // made-up value that is the made-up value, otherwise the real one.
  const bool held = (mode == SimMode::Fail) && (s.mode == SimMode::Value || (same_failure && s.held));
  s.mode    = mode;
  s.value   = (mode == SimMode::Value) ? value : (held ? s.value : 0.0f);
  s.held    = held;
  s.last_ms = last_ms;
  if (!same_failure) {
    s.since_ms = now_ms;
  }
}

void AlarmSim::clear()
{
  for (Slot &s : slots_) {
    s = Slot();
  }
}

uint32_t AlarmSim::leftMs(SimChannel channel, uint32_t now_ms) const
{
  const Slot &s = slots_[static_cast<int>(channel)];
  if (s.mode == SimMode::Real) {
    return 0;
  }
  const uint32_t gone = now_ms - s.since_ms;
  return (gone < s.last_ms) ? (s.last_ms - gone) : 0;
}

bool AlarmSim::apply(AlarmInputs *in, uint32_t now_ms)
{
  bool any = false;
  for (int i = 0; i < kSimChannels; ++i) {
    Slot &s = slots_[i];
    if (s.mode == SimMode::Real) {
      continue;
    }
    if (now_ms - s.since_ms >= s.last_ms) {
      s = Slot(); // its time is over: the real measurement again
      continue;
    }
    any = true;
    // A time of 0 means "never" to the checks.
    const uint32_t now   = (now_ms != 0) ? now_ms : 1;
    const uint32_t since = (s.since_ms != 0) ? s.since_ms : 1;
    switch (static_cast<SimChannel>(i)) {
      case SimChannel::Air:
        if (s.mode == SimMode::Value) {
          in->air_c     = s.value;
          in->air_ok_ms = now;
        } else {
          // As a real failure of every source of air temperature: the
          // temperature keeps its last good reading, and that reading is the
          // one from before (finding PRB-87). The humidity reads 0, as a real
          // one does once it is stale.
          if (s.held) {
            in->air_c = s.value;
          }
          in->humidity_pct = 0.0f;
          in->air_ok_ms    = since;
        }
        break;
      case SimChannel::Skin:
        if (s.mode == SimMode::Value) {
          in->skin_c     = s.value;
          in->skin_ok_ms = now;
        } else {
          if (s.held) {
            in->skin_c = s.value;
          }
          in->skin_ok_ms = since; // a probe that read and stopped
        }
        break;
      case SimChannel::Humidity:
        in->humidity_pct = s.value;
        break;
      case SimChannel::Voltage:
        in->system_voltage         = s.value;
        in->supply_monitor_present = true;
        break;
      case SimChannel::Mains:
        // What the detector samples, not its result: it still needs its two
        // readings to declare, ten to withdraw and to have seen the mains.
        in->mains_valid   = (s.mode == SimMode::Value);
        in->mains_present = (s.mode == SimMode::Value) && s.value >= 0.5f;
        break;
      case SimChannel::HeaterMonitor:
        // What its check is given, not its result: the alarm still waits
        // its minute after `hmon=1` or the end of `hmon=fail`.
        in->heater_monitor_lost = (s.mode == SimMode::Fail);
        break;
    }
  }
  return any;
}
