#include "fan_control.h"

FanControl::FanControl()
    : pid_(kFanKp, kFanKi, kFanKd, PidV1::Proportional::OnError, PidV1::Direction::Direct)
{
  // PIDInit() of the current firmware.
  pid_.setAutomatic(false, 0.0);
  pid_.setOutputLimits(static_cast<double>(kFanPidMinDuty), static_cast<double>(kFanPwmMax));
  pid_.setSampleTime(kFanPidSampleMs);
}

FanOutputs FanControl::update(const FanSetup &setup, const FanInputs &in, uint32_t now_ms)
{
  const bool commanded   = in.commanded;
  const bool energised   = commanded && !in.must_cut;
  const bool loop_fitted = setup.has_feedback && setup.pid_enabled;

  // --- turnFans(): the open-loop part --------------------------------------
  if (loop_fitted) {
    if (commanded) {
      // Start (or hold) at the stored duty. Once the loop has taken over its
      // output is not overwritten.
      if (!pid_.automatic()) {
        ctl_duty_ = setup.ctl_pwm;
      }
    } else {
      pid_.setAutomatic(false, in.rpm);
      pid_.setOutput(0.0);
      ctl_duty_ = 0;
    }
  } else {
    // No tachometer, or loop disabled (fanPidApplyRam()): fixed duty.
    pid_.setAutomatic(false, in.rpm);
    ctl_duty_ = commanded ? setup.ctl_pwm : 0;
  }

  // --- PIDHandler(): the speed loop ----------------------------------------
  const bool active = loop_fitted && energised;
  if (active && !was_active_) {
    active_since_ms_ = now_ms;
  }
  was_active_ = active;
  if (active) {
    if (pid_.automatic()) {
      pid_.compute(in.rpm, kFanTargetRpm, now_ms);
      ctl_duty_ = static_cast<uint32_t>(pid_.output()); // truncated, as ledcWrite() does
    } else if (static_cast<uint32_t>(now_ms - active_since_ms_) >= kFanSpinupGraceMs) {
      // The fan is at about its target in open loop: the loop starts from the
      // duty it is already running at.
      pid_.setOutput(static_cast<double>(setup.ctl_pwm));
      pid_.setAutomatic(true, in.rpm);
    }
  }
  // Not active with the loop closed (an alarm cut): nothing is written, the
  // duty keeps its last value and the loop resumes when the cut ends.

  FanOutputs out  = {};
  out.commanded   = commanded;
  out.energised   = energised;
  out.supply_duty = energised ? setup.supply_pwm : 0;
  out.ctl_duty    = ctl_duty_;
  out.loop_closed = pid_.automatic();
  out.pid_output  = pid_.output();
  return out;
}
