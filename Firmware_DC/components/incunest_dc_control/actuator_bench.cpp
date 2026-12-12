#include "actuator_bench.h"

#include <cstring>

namespace {

constexpr int kMaxWord = 24;

// Decimal number of at most 5 digits filling the whole text.
bool parseNumber(const char *text, uint32_t *value)
{
  if (*text == '\0') {
    return false;
  }
  uint32_t v = 0;
  int digits = 0;
  for (; *text != '\0'; ++text) {
    if (*text < '0' || *text > '9' || ++digits > 5) {
      return false;
    }
    v = v * 10u + static_cast<uint32_t>(*text - '0');
  }
  *value = v;
  return true;
}

bool parseChoice(const char *text, const char *yes, const char *no, BenchChoice *choice)
{
  if (strcmp(text, yes) == 0) {
    *choice = BenchChoice::Yes;
  } else if (strcmp(text, no) == 0) {
    *choice = BenchChoice::No;
  } else if (strcmp(text, "stored") == 0) {
    *choice = BenchChoice::Stored;
  } else {
    return false;
  }
  return true;
}

bool parseWord(const char *word, ActuatorBenchOrder *order)
{
  if (strcmp(word, "clear") == 0) {
    order->clear = true;
    return true;
  }
  if (strcmp(word, "selftest") == 0) {
    order->selftest = true;
    return true;
  }
  const char *eq = strchr(word, '=');
  if (eq == nullptr) {
    return false;
  }
  const size_t key_len = static_cast<size_t>(eq - word);
  const char *value    = eq + 1;
  const auto key       = [&](const char *name) {
    return strlen(name) == key_len && strncmp(word, name, key_len) == 0;
  };
  if (key("fan")) {
    if (strcmp(value, "on") == 0) {
      order->fan_on = true;
    } else if (strcmp(value, "auto") == 0) {
      order->fan_on = false;
    } else {
      return false;
    }
    order->has_fan = true;
    return true;
  }
  if (key("loop")) {
    order->has_loop = true;
    return parseChoice(value, "closed", "open", &order->loop);
  }
  if (key("tach")) {
    order->has_tach = true;
    return parseChoice(value, "yes", "no", &order->tach);
  }
  if (key("ctl")) {
    order->has_ctl = true;
    if (strcmp(value, "stored") == 0) {
      order->ctl_pwm = 0;
      return true;
    }
    return parseNumber(value, &order->ctl_pwm) && order->ctl_pwm >= 1 &&
           order->ctl_pwm <= kFanPwmMax;
  }
  if (key("for")) {
    uint32_t seconds = 0;
    if (!parseNumber(value, &seconds) || seconds < 1 || seconds > kActuatorBenchMaxMs / 1000u) {
      return false;
    }
    order->last_ms = seconds * 1000u;
    return true;
  }
  return false;
}

} // namespace

bool actuatorBenchParse(const char *text, ActuatorBenchOrder *out)
{
  if (text == nullptr || out == nullptr) {
    return false;
  }
  ActuatorBenchOrder order = {};
  order.last_ms            = kActuatorBenchDefaultMs;
  int words                = 0;
  const char *p            = text;
  while (*p != '\0') {
    while (*p == ' ') {
      ++p;
    }
    if (*p == '\0') {
      break;
    }
    char word[kMaxWord + 1];
    int n = 0;
    while (*p != '\0' && *p != ' ') {
      if (n >= kMaxWord) {
        return false;
      }
      word[n++] = *p++;
    }
    word[n] = '\0';
    if (!parseWord(word, &order)) {
      return false;
    }
    ++words;
  }
  if (words == 0) {
    return false;
  }
  *out = order;
  return true;
}

void ActuatorBench::apply(const ActuatorBenchOrder &order, uint32_t now_ms)
{
  if (order.clear) {
    *this = ActuatorBench();
  }
  if (order.has_fan) {
    fan_on_ = order.fan_on;
  }
  if (order.has_loop) {
    loop_ = order.loop;
  }
  if (order.has_tach) {
    tach_ = order.tach;
  }
  if (order.has_ctl) {
    ctl_pwm_ = order.ctl_pwm;
  }
  if (order.selftest && !order.clear && !order.has_fan && !order.has_loop && !order.has_tach &&
      !order.has_ctl) {
    return; // the test alone: the orders in force keep their time
  }
  since_ms_ = now_ms;
  last_ms_  = order.last_ms;
}

bool ActuatorBench::inForce() const
{
  return fan_on_ || loop_ != BenchChoice::Stored || tach_ != BenchChoice::Stored || ctl_pwm_ != 0;
}

bool ActuatorBench::update(uint32_t now_ms)
{
  if (!inForce()) {
    return false;
  }
  if (static_cast<uint32_t>(now_ms - since_ms_) >= last_ms_) {
    *this = ActuatorBench();
    return false;
  }
  return true;
}

FanSetup ActuatorBench::setup(const FanSetup &stored) const
{
  FanSetup s = stored;
  if (loop_ != BenchChoice::Stored) {
    s.pid_enabled = (loop_ == BenchChoice::Yes);
  }
  if (tach_ != BenchChoice::Stored) {
    s.has_feedback = (tach_ == BenchChoice::Yes);
  }
  if (ctl_pwm_ != 0) {
    s.ctl_pwm = ctl_pwm_;
  }
  return s;
}

uint32_t ActuatorBench::leftMs(uint32_t now_ms) const
{
  if (!inForce()) {
    return 0;
  }
  const uint32_t gone = now_ms - since_ms_;
  return (gone < last_ms_) ? (last_ms_ - gone) : 0;
}
