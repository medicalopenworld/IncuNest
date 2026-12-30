/*
 * The fan of the incubator (step B1 of E1.2), as pure logic: what to write to
 * its two PWM outputs at each moment, given whether it is ordered on, whether
 * an alarm takes it down, and its speed.
 *
 * Port of the fan part of three functions of the current firmware, which
 * between them drive the fan: turnFans() and fanPidApplyRam()
 * (src/system/Actuators.cpp) and the last block of PIDHandler()
 * (src/system/PID.cpp). Same gains, limits and times.
 *
 *   - Ordered on, the fan starts in open loop at the stored duty (ctl_pwm).
 *   - After kFanSpinupGraceMs the speed loop takes over from that same duty,
 *     without a jump, and trims it to hold kFanTargetRpm. Closing the loop
 *     during the mechanical spin-up wound the duty far past its working point
 *     (about 6000 rpm on a 4000 target).
 *   - A unit without tachometer, or with the loop disabled, stays at the
 *     stored duty.
 *   - Ordered off: both outputs to 0 and the loop back to manual.
 *
 * Two outputs, as on the board, because two fan wirings are in use:
 *   - Four-wire fan on connector J5 (FAN): fed from the common enable of the
 *     actuators; its speed follows `ctl_duty` (FAN_CTL, open drain) and it
 *     gives a tachometer signal.
 *   - Two-wire fan on the FAN AUX terminals of J3: fed through Q4, which
 *     `supply_duty` (FAN) drives. No speed input and no tachometer: it runs
 *     at full speed, and the unit is set up as "no speed feedback".
 * Both outputs are always written; which one matters depends on the wiring.
 *
 * `must_cut` (undervoltage, heater fault on a unit without tachometer, or a
 * heater that takes current while ordered off): the supply output goes to 0
 * and the loop stops computing, but `ctl_duty` keeps its last value. That
 * stops a fan wired to J3 and does NOT stop one wired to J5, so the caller
 * drops the common enable of the actuators as well while `must_cut` is up
 * (finding PRB-47, decided on 2026-12-22): that stops both.
 *
 * One difference with the current firmware: there, the open-loop part runs
 * once per line of the display (about once a second) and the loop every
 * millisecond; here everything runs in every update(), so an order to stop
 * takes effect at once.
 */
#pragma once

#include <cstdint>

#include "pid_v1.h"

// board.h and tasks/PID.h of the current firmware.
inline constexpr double kFanTargetRpm        = 4000.0; // FAN_TARGET_RPM
inline constexpr double kFanKp               = 0.03;   // KP_FAN
inline constexpr double kFanKi               = 0.05;   // KI_FAN
inline constexpr double kFanKd               = 0.0;    // KD_FAN
inline constexpr uint32_t kFanPidSampleMs    = 200;    // PID_FAN_SAMPLE_TIME
// Floor of the loop: a corrupt speed reading must not leave the fan almost
// stopped with the heater on.
inline constexpr uint32_t kFanPidMinDuty     = 100;    // FAN_PID_MIN_DUTY
inline constexpr uint32_t kFanPwmMax         = 255;    // PWM_MAX_VALUE, 8 bits
inline constexpr uint32_t kFanSpinupGraceMs  = 6000;   // FAN_SPINUP_GRACE_MS

// What the unit has stored (settings.h), or what the bench puts in its place.
struct FanSetup {
  bool has_feedback;   // the unit has a tachometer: always, in the product (finding
                       // PRB-51); only the bench says otherwise (`tach=no`)
  bool pid_enabled;
  uint32_t ctl_pwm;    // open-loop duty of FAN_CTL, 1..255
  uint32_t supply_pwm; // duty of FAN, 1..255
};

struct FanInputs {
  bool commanded; // a control or the phototherapy is on
  bool must_cut;  // an alarm takes the fan down
  double rpm;
};

struct FanOutputs {
  bool commanded;       // the order, as received
  bool energised;       // commanded and not cut: what the fan-failure check judges
  uint32_t supply_duty; // FAN, 0..255
  uint32_t ctl_duty;    // FAN_CTL, 0..255
  bool loop_closed;     // the speed loop is regulating
  double pid_output;    // output of the loop (what the blocked-outlet check looks at)
};

class FanControl {
 public:
  FanControl();

  // Call at a steady rate, well above the sample time of the loop.
  FanOutputs update(const FanSetup &setup, const FanInputs &in, uint32_t now_ms);

 private:
  PidV1 pid_;
  bool was_active_          = false;
  uint32_t active_since_ms_ = 0;
  uint32_t ctl_duty_        = 0;
};
