#include "humidifier_control.h"

#include <cmath>

HumidifierControl::HumidifierControl()
    : pid_(kHumidifierKp, kHumidifierKi, kHumidifierKd, PidV1::Proportional::OnError,
           PidV1::Direction::Direct)
{
  // PIDInit() of the current firmware.
  pid_.setAutomatic(false, 0.0);
}

// startPID(humidityPID).
void HumidifierControl::start(double input, uint32_t now_ms)
{
  window_start_ms_ = now_ms;
  pid_.setTunings(kHumidifierKp, 0.0, kHumidifierKd);
  ki_on_ = false;
  pid_.setOutputLimits(kHumidifierOutputMinMs, kHumidifierOutputMaxMs);
  pid_.setSampleTime(kHumidifierPidSampleMs);
  pid_.setAutomatic(true, input);
}

HumidifierOutputs HumidifierControl::update(const HumidifierInputs &in, uint32_t now_ms)
{
  const bool numbers = std::isfinite(in.humidity_pct) && std::isfinite(in.setpoint_pct);
  const bool reading = in.reading_valid && numbers;

  // checkUsbFault(): only while the humidifier is on.
  bool trip_now = false;
  if (!in.control_on) {
    tripped_ = false;
  } else if (in.usb_fault && was_on_) {
    tripped_ = true;
    trip_now = true;
  }

  // --- what every line of the display does ----------------------------------
  if (!in.control_on || tripped_) {
    pid_.setAutomatic(false, in.humidity_pct);
  } else if (!pid_.automatic() && reading) {
    start(in.humidity_pct, now_ms);
  }

  // --- humidity block of PIDHandler() ----------------------------------------
  bool on = false;
  if (pid_.automatic()) {
    if (reading) {
      // The integral gain only inside the band, on either side (finding
      // PRB-68), as the air loop of the heater.
      const bool near = std::fabs(in.humidity_pct - in.setpoint_pct) < kHumidifierIntegralBand;
      if (near && !ki_on_) {
        pid_.setTunings(kHumidifierKp, kHumidifierKi, kHumidifierKd);
        ki_on_ = true;
      } else if (!near && ki_on_) {
        pid_.setTunings(kHumidifierKp, 0.0, kHumidifierKd);
        ki_on_ = false;
      }
      pid_.compute(in.humidity_pct, in.setpoint_pct, now_ms);
      if (!std::isfinite(pid_.output())) {
        pid_.setOutput(0.0);
      }
    }
    if (static_cast<uint32_t>(now_ms - window_start_ms_) > kHumidifierWindowMs) {
      window_start_ms_ += kHumidifierWindowMs; // time to shift the window
    }
    const double gone = static_cast<double>(static_cast<uint32_t>(now_ms - window_start_ms_));
    on                = pid_.output() > 0.0 && !(pid_.output() < gone);
  }

  HumidifierOutputs out = {};
  out.regulating        = pid_.automatic();
  out.no_reading        = in.control_on && !tripped_ && !reading;
  out.cut               = out.regulating && in.must_cut;
  out.tripped           = tripped_;
  out.trip_now          = trip_now;
  out.pid_output_ms     = pid_.output();
  out.window_ms         = out.regulating ? static_cast<uint32_t>(now_ms - window_start_ms_) : 0;
  out.on                = on && reading && !in.must_cut;
  was_on_               = out.on;
  return out;
}
