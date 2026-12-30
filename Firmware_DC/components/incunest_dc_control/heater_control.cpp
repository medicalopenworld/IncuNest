#include "heater_control.h"

#include <cmath>

HeaterControl::HeaterControl()
    : air_(kHeaterAirKp, kHeaterAirKi, kHeaterAirKd, PidV1::Proportional::OnError,
           PidV1::Direction::Direct),
      skin_(kHeaterSkinKp, kHeaterSkinKi, kHeaterSkinKd, PidV1::Proportional::OnError,
            PidV1::Direction::Direct)
{
  // PIDInit() of the current firmware.
  air_.setAutomatic(false, 0.0);
  skin_.setAutomatic(false, 0.0);
}

// SetOutputLimits(0, heaterSafeMAXPWM) on every loop that is running. Each
// loop clips the shared output, so it goes in and comes out of each of them.
void HeaterControl::applyRampLimit(void)
{
  PidV1 *const loops[] = {&air_, &skin_};
  for (PidV1 *pid : loops) {
    if (pid->automatic()) {
      pid->setOutput(output_);
      pid->setOutputLimits(0.0, static_cast<double>(ramp_max_));
      output_ = pid->output();
    }
  }
}

// heaterPowerConsumptionCheck(). It runs whether or not a loop does, so with
// the control off the top climbs back to the maximum.
void HeaterControl::rampCheck(const HeaterInputs &in)
{
  // Only a new sample counts. If the current monitor stops answering the
  // counter stops too, and the top stays where it is instead of climbing
  // without a measurement.
  if (in.current_seq == last_seq_) {
    return;
  }
  last_seq_ = in.current_seq;
  if (++ramp_samples_ < kHeaterRampSamples) {
    return;
  }
  ramp_samples_    = 0;
  const int before = ramp_max_;
  if (in.current_a > in.max_amps) {
    ramp_max_ -= kHeaterRampStep;
    if (ramp_max_ < 0) {
      ramp_max_ = 0;
    }
  } else if (in.current_a < in.max_amps - kHeaterSafeMarginA) {
    ramp_max_ += kHeaterRampStep;
    if (ramp_max_ > kHeaterPwmMax) {
      ramp_max_ = kHeaterPwmMax;
    }
  }
  if (ramp_max_ != before) {
    applyRampLimit();
  }
}

// startPID().
void HeaterControl::startLoop(bool air, double input)
{
  PidV1 &pid = air ? air_ : skin_;
  if (pid.automatic()) {
    return;
  }
  if (!air_.automatic() && !skin_.automatic()) {
    // The control starts: the heater comes in gradually.
    ramp_max_     = kHeaterStartPwm;
    ramp_samples_ = 0;
  }
  if (air) {
    pid.setTunings(kHeaterAirKp, 0.0, kHeaterAirKd);
    air_ki_on_ = false;
  } else {
    pid.setTunings(kHeaterSkinKp, 0.0, kHeaterSkinKd);
    skin_ki_on_ = false;
  }
  pid.setSampleTime(kHeaterPidSampleMs);
  pid.setOutput(output_);
  pid.setAutomatic(true, input);
  pid.setOutputLimits(0.0, static_cast<double>(ramp_max_));
  output_ = pid.output();
}

HeaterOutputs HeaterControl::update(const HeaterInputs &in, uint32_t now_ms)
{
  // --- main loop: what every line of the display does -----------------------
  if (in.control_on) {
    // One loop at a time: the loop of the other mode is stopped (PRB-54). The
    // loop of the mode in force then starts as after switching the control on,
    // from the bottom of the ramp.
    (in.air_mode ? skin_ : air_).setAutomatic(false, in.air_mode ? in.skin_c : in.air_c);
    // A loop is never started on a reading that is not a number. It would
    // keep it as its last input, and its first output would not be a number
    // either: on the bench (2026-12-14, control resumed after a reset, before
    // the first reading of the sensor) that output reached the pin as full
    // duty for one sample of the loop, 4 s, past the ramp and the supply cap.
    const double input = in.air_mode ? in.air_c : in.skin_c;
    if (std::isfinite(input)) {
      startLoop(in.air_mode, input);
    }
  } else {
    air_.setAutomatic(false, in.air_c);
    skin_.setAutomatic(false, in.skin_c);
  }

  // --- PIDHandler() ---------------------------------------------------------
  rampCheck(in);

  // The end of an alarm cut: back to the start of the ramp.
  if (was_cut_ && !in.must_cut && (air_.automatic() || skin_.automatic())) {
    ramp_max_     = kHeaterStartPwm;
    ramp_samples_ = 0;
    applyRampLimit();
  }
  was_cut_ = in.must_cut;

  // The loop of the mode in force is not running: it is waiting for its
  // first reading.
  bool no_reading = in.control_on && !(in.air_mode ? air_ : skin_).automatic();
  if (air_.automatic()) {
    if (std::isfinite(in.air_c) && std::isfinite(in.setpoint_c)) {
      const bool near = std::fabs(in.air_c - in.setpoint_c) < kHeaterIntegralBandC;
      if (near && !air_ki_on_) {
        air_.setTunings(kHeaterAirKp, kHeaterAirKi, kHeaterAirKd);
        air_ki_on_ = true;
      } else if (!near && air_ki_on_) {
        air_.setTunings(kHeaterAirKp, 0.0, kHeaterAirKd);
        air_ki_on_ = false;
      }
      if (air_.compute(in.air_c, in.setpoint_c, now_ms)) {
        output_ = air_.output();
      }
    } else if (in.air_mode) {
      no_reading = true;
    }
  }
  if (skin_.automatic()) {
    if (std::isfinite(in.skin_c) && std::isfinite(in.setpoint_c)) {
      // As the air loop (finding PRB-56): the integral gain only inside the
      // band. The current firmware never takes it away from the skin loop.
      const bool near = std::fabs(in.skin_c - in.setpoint_c) < kHeaterIntegralBandC;
      if (near && !skin_ki_on_) {
        skin_.setTunings(kHeaterSkinKp, kHeaterSkinKi, kHeaterSkinKd);
        skin_ki_on_ = true;
      } else if (!near && skin_ki_on_) {
        skin_.setTunings(kHeaterSkinKp, 0.0, kHeaterSkinKd);
        skin_ki_on_ = false;
      }
      if (skin_.compute(in.skin_c, in.setpoint_c, now_ms)) {
        output_ = skin_.output();
      }
    } else if (!in.air_mode) {
      no_reading = true;
    }
  }

  // Whatever the loops did, what is not a number heats nothing and does not
  // stay in the shared output.
  if (!std::isfinite(output_)) {
    output_ = 0.0;
  }

  HeaterOutputs out = {};
  out.air_loop      = air_.automatic();
  out.skin_loop     = skin_.automatic();
  out.regulating    = out.air_loop || out.skin_loop;
  out.pid_output    = output_;
  out.ramp_max      = ramp_max_;
  out.no_reading    = no_reading;
  if (out.regulating) {
    // heaterDutyForSupply(HeaterPIDOutput) * !ongoingCriticalAlarm()
    double duty = (output_ < 0.0) ? 0.0 : output_;
    // The limits of the loops already keep it under the top of the ramp; this
    // holds it there whatever they gave.
    if (duty > static_cast<double>(ramp_max_)) {
      duty = static_cast<double>(ramp_max_);
    }
    const double cap = static_cast<double>(in.supply_cap);
    out.capped       = duty > cap;
    if (out.capped) {
      duty = cap;
    }
    out.cut        = in.must_cut;
    out.no_reading = no_reading;
    out.duty       = (in.must_cut || no_reading) ? 0u : static_cast<uint32_t>(duty);
  }
  return out;
}
