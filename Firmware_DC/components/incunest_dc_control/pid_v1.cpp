#include "pid_v1.h"

namespace {

double clamp(double value, double min, double max)
{
  if (value > max) {
    return max;
  }
  if (value < min) {
    return min;
  }
  return value;
}

} // namespace

PidV1::PidV1(double kp, double ki, double kd, Proportional p_on, Direction direction,
             uint32_t now_ms)
    : p_on_(p_on), direction_(direction), last_ms_(now_ms - sample_ms_)
{
  setTunings(kp, ki, kd, p_on);
}

bool PidV1::compute(double input, double setpoint, uint32_t now_ms)
{
  if (!automatic_) {
    return false;
  }
  if (static_cast<uint32_t>(now_ms - last_ms_) < sample_ms_) {
    return false;
  }
  const double error   = setpoint - input;
  const double d_input = input - last_input_;
  output_sum_ += ki_ * error;
  if (p_on_ == Proportional::OnMeasurement) {
    output_sum_ -= kp_ * d_input;
  }
  output_sum_ = clamp(output_sum_, out_min_, out_max_);

  double output = (p_on_ == Proportional::OnError) ? kp_ * error : 0.0;
  output += output_sum_ - kd_ * d_input;
  output_ = clamp(output, out_min_, out_max_);

  last_input_ = input;
  last_ms_    = now_ms;
  return true;
}

void PidV1::setAutomatic(bool automatic, double input)
{
  if (automatic && !automatic_) {
    output_sum_ = clamp(output_, out_min_, out_max_);
    last_input_ = input;
  }
  automatic_ = automatic;
}

void PidV1::setOutputLimits(double min, double max)
{
  if (min >= max) {
    return;
  }
  out_min_ = min;
  out_max_ = max;
  if (automatic_) {
    output_     = clamp(output_, out_min_, out_max_);
    output_sum_ = clamp(output_sum_, out_min_, out_max_);
  }
}

void PidV1::setSampleTime(uint32_t sample_ms)
{
  if (sample_ms == 0) {
    return;
  }
  const double ratio = static_cast<double>(sample_ms) / static_cast<double>(sample_ms_);
  ki_ *= ratio;
  kd_ /= ratio;
  sample_ms_ = sample_ms;
}

void PidV1::setTunings(double kp, double ki, double kd)
{
  setTunings(kp, ki, kd, p_on_);
}

void PidV1::setTunings(double kp, double ki, double kd, Proportional p_on)
{
  if (kp < 0.0 || ki < 0.0 || kd < 0.0) {
    return;
  }
  p_on_ = p_on;
  const double sample_s = static_cast<double>(sample_ms_) / 1000.0;
  kp_ = kp;
  ki_ = ki * sample_s;
  kd_ = kd / sample_s;
  if (direction_ == Direction::Reverse) {
    kp_ = -kp_;
    ki_ = -ki_;
    kd_ = -kd_;
  }
}
