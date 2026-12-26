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
  if (strcmp(word, "heattest") == 0) {
    order->heattest = true;
    return true;
  }
  if (strcmp(word, "stucktest") == 0) {
    order->stucktest = true;
    return true;
  }
  if (strcmp(word, "lockclear") == 0) {
    order->lockclear = true;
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
  if (key("heat")) {
    order->has_heat = true;
    if (strcmp(value, "off") == 0) {
      order->heat_duty = 0;
      return true;
    }
    return parseNumber(value, &order->heat_duty) && order->heat_duty <= kHeaterBenchMaxDuty;
  }
  if (key("hum")) {
    if (strcmp(value, "on") == 0) {
      order->hum_on = true;
    } else if (strcmp(value, "off") == 0) {
      order->hum_on = false;
    } else {
      return false;
    }
    order->has_hum = true;
    return true;
  }
  if (key("lamp")) {
    order->has_lamp = true;
    if (strcmp(value, "off") == 0) {
      order->lamp_duty = 0;
      return true;
    }
    return parseNumber(value, &order->lamp_duty) && order->lamp_duty <= kLampBenchMaxDuty;
  }
  if (key("for")) {
    uint32_t seconds = 0;
    if (!parseNumber(value, &seconds) || seconds < 1 || seconds > kActuatorBenchMaxMs / 1000u) {
      return false;
    }
    order->last_ms = seconds * 1000u;
    order->has_for = true;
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

void ActuatorBench::clearGeneral(void)
{
  fan_on_  = false;
  loop_    = BenchChoice::Stored;
  tach_    = BenchChoice::Stored;
  ctl_pwm_ = 0;
}

void ActuatorBench::apply(const ActuatorBenchOrder &order, uint32_t now_ms)
{
  if (order.clear) {
    *this = ActuatorBench();
  }
  if (order.has_heat) {
    heat_duty_     = order.heat_duty;
    heat_since_ms_ = now_ms;
    heat_last_ms_  = !order.has_for ? kHeaterBenchDefaultMs
                     : (order.last_ms < kHeaterBenchMaxMs) ? order.last_ms : kHeaterBenchMaxMs;
  }
  if (order.has_hum) {
    hum_on_       = order.hum_on;
    hum_since_ms_ = now_ms;
    hum_last_ms_  = !order.has_for ? kHumidifierBenchDefaultMs
                    : (order.last_ms < kHumidifierBenchMaxMs) ? order.last_ms
                                                              : kHumidifierBenchMaxMs;
  }
  if (order.has_lamp) {
    lamp_duty_     = order.lamp_duty;
    lamp_since_ms_ = now_ms;
    lamp_last_ms_  = !order.has_for ? kLampBenchDefaultMs
                     : (order.last_ms < kLampBenchMaxMs) ? order.last_ms : kLampBenchMaxMs;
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
  const bool general = order.clear || order.has_fan || order.has_loop || order.has_tach ||
                       order.has_ctl;
  if (!general && (order.selftest || order.heattest || order.stucktest || order.lockclear ||
                   order.has_heat || order.has_hum || order.has_lamp)) {
    return; // a test, the heater, the humidifier or the lamp alone: the rest keeps its time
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
  if (heat_duty_ != 0 && static_cast<uint32_t>(now_ms - heat_since_ms_) >= heat_last_ms_) {
    heat_duty_ = 0;
  }
  if (hum_on_ && static_cast<uint32_t>(now_ms - hum_since_ms_) >= hum_last_ms_) {
    hum_on_ = false;
  }
  if (lamp_duty_ != 0 && static_cast<uint32_t>(now_ms - lamp_since_ms_) >= lamp_last_ms_) {
    lamp_duty_ = 0;
  }
  if (inForce() && static_cast<uint32_t>(now_ms - since_ms_) >= last_ms_) {
    clearGeneral();
  }
  return inForce() || heat_duty_ != 0 || hum_on_ || lamp_duty_ != 0;
}

uint32_t ActuatorBench::lampLeftMs(uint32_t now_ms) const
{
  if (lamp_duty_ == 0) {
    return 0;
  }
  const uint32_t gone = now_ms - lamp_since_ms_;
  return (gone < lamp_last_ms_) ? (lamp_last_ms_ - gone) : 0;
}

uint32_t ActuatorBench::humLeftMs(uint32_t now_ms) const
{
  if (!hum_on_) {
    return 0;
  }
  const uint32_t gone = now_ms - hum_since_ms_;
  return (gone < hum_last_ms_) ? (hum_last_ms_ - gone) : 0;
}

uint32_t ActuatorBench::heatLeftMs(uint32_t now_ms) const
{
  if (heat_duty_ == 0) {
    return 0;
  }
  const uint32_t gone = now_ms - heat_since_ms_;
  return (gone < heat_last_ms_) ? (heat_last_ms_ - gone) : 0;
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
