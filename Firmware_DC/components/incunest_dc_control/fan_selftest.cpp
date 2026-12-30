#include "fan_selftest.h"

#include <cmath>

FanSelfTest::FanSelfTest()
    : pid_(kFanKp, kFanKi, kFanKd, PidV1::Proportional::OnError, PidV1::Direction::Direct)
{
  pid_.setAutomatic(false, 0.0);
  pid_.setOutputLimits(static_cast<double>(kFanPidMinDuty), static_cast<double>(kFanPwmMax));
  pid_.setSampleTime(kFanPidSampleMs);
}

void FanSelfTest::enter(FanTestPhase phase, uint32_t now_ms)
{
  phase_    = phase;
  phase_ms_ = now_ms;
  samples_  = 0;
  sum_      = 0.0f;
  over_max_ = 0;
}

void FanSelfTest::finish()
{
  pid_.setAutomatic(false, 0.0);
  ctl_duty_    = 0;
  report_.done = true;
  phase_       = FanTestPhase::Done;
}

void FanSelfTest::start(const FanSetup &stored, uint32_t now_ms)
{
  setup_    = stored;
  report_   = FanTestReport();
  have_seq_ = false;
  ctl_duty_ = 0;
  pid_.setAutomatic(false, 0.0);
  enter(FanTestPhase::Offset, now_ms);
}

FanTestDrive FanSelfTest::drive() const
{
  FanTestDrive d = {};
  d.running      = running();
  const bool on  = phase_ == FanTestPhase::Current || phase_ == FanTestPhase::Tach ||
                   phase_ == FanTestPhase::Loop;
  d.supply_duty  = on ? setup_.supply_pwm : 0;
  d.ctl_duty     = on ? ctl_duty_ : 0;
  return d;
}

FanTestDrive FanSelfTest::update(const FanTestInputs &in, uint32_t now_ms)
{
  if (!running()) {
    return drive();
  }
  // The sample that was already there when the test started says nothing
  // about this phase: only the ones that arrive afterwards count.
  bool fresh = false;
  if (!have_seq_) {
    have_seq_ = true;
    last_seq_ = in.amps_seq;
  } else if (in.amps_seq != last_seq_) {
    last_seq_ = in.amps_seq;
    fresh     = true;
  }
  const uint32_t in_phase = now_ms - phase_ms_;

  switch (phase_) {
    case FanTestPhase::Offset:
      if (fresh) {
        sum_ += in.amps;
        if (++samples_ >= kFanTestOffsetSamples) {
          report_.offset_a = sum_ / static_cast<float>(samples_);
          ctl_duty_        = setup_.ctl_pwm;
          enter(FanTestPhase::Current, now_ms);
        }
      } else if (in_phase >= kFanTestOffsetMaxMs) {
        report_.no_monitor = true;
        finish();
      }
      break;

    case FanTestPhase::Current: {
      bool over = false, settled = false;
      if (fresh && in_phase >= kFanTestSettleMs) {
        const float amps = in.amps - report_.offset_a;
        report_.amps     = amps;
        if (!std::isfinite(amps)) {
          // Not a number: every comparison below would be false and the
          // test would pass. No usable reading: a fault.
          report_.no_monitor = true;
          finish();
          break;
        }
        window_[samples_ % kFanTestWindow] = amps;
        ++samples_;
        // Two readings in a row above the maximum: no need to wait further.
        over_max_ = (amps > kFanTestMaxA) ? over_max_ + 1 : 0;
        over      = over_max_ >= 2;
        if (samples_ >= kFanTestWindow) {
          float lo = window_[0], hi = window_[0];
          for (int i = 1; i < kFanTestWindow; ++i) {
            lo = (window_[i] < lo) ? window_[i] : lo;
            hi = (window_[i] > hi) ? window_[i] : hi;
          }
          settled = (hi - lo) < (kFanTestMaxA - kFanTestMinA) * kFanTestStableRatio &&
                    amps >= kFanTestMinA && amps <= kFanTestMaxA;
        }
      }
      if (!over && !settled && in_phase < kFanTestCurrentMaxMs) {
        break;
      }
      if (samples_ == 0) {
        report_.no_monitor = true;
        finish();
      } else if (report_.amps < kFanTestMinA) {
        report_.current_low = true;
        finish();
      } else if (report_.amps > kFanTestMaxA) {
        report_.current_high = true;
        finish();
      } else {
        enter(FanTestPhase::Tach, now_ms);
      }
      break;
    }

    case FanTestPhase::Tach:
      if (in_phase < kFanTestTachMs) {
        break;
      }
      report_.rpm              = in.rpm;
      report_.feedback_decided = true;
      report_.has_feedback     = in.rpm > 0.0;
      // No speed at all is a failure too: the tachometer is mandatory
      // (finding PRB-51).
      report_.rpm_low          = !(in.rpm >= kFanTestMinRpm);
      if (setup_.pid_enabled && !report_.rpm_low) {
        // Seeded at the duty the fan already runs at, so the two seconds
        // measure a trim that has converged and not a wind-up from zero.
        pid_.setOutput(static_cast<double>(setup_.ctl_pwm));
        pid_.setAutomatic(true, in.rpm);
        enter(FanTestPhase::Loop, now_ms);
      } else {
        finish();
      }
      break;

    case FanTestPhase::Loop:
      pid_.compute(in.rpm, kFanTargetRpm, now_ms);
      ctl_duty_ = static_cast<uint32_t>(pid_.output());
      if (in_phase >= kFanTestLoopMs) {
        report_.loop_checked   = true;
        report_.loop_duty      = pid_.output();
        report_.outlet_blocked = report_.loop_duty > kFanTestBlockedDuty;
        finish();
      }
      break;

    case FanTestPhase::Idle:
    case FanTestPhase::Done:
    default:
      break;
  }
  return drive();
}
