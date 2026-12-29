/*
 * Start-up test of the fan (step B1 of E1.2): the fan part of actuatorsTest()
 * of the current firmware (src/system/initHardware.cpp), as a state machine
 * that the control task steps. No hardware here.
 *
 *   1. Offset   fan outputs at zero, with the common enable already up (as in
 *               the current firmware): what the monitor reads before the fan
 *               is ordered on.
 *   2. Current  fan on at its stored duties. The current, less the offset,
 *               must settle between 0.03 and 0.8 A. Below: no fan, or its
 *               wiring is open. Above: short circuit or a stalled motor.
 *               Either way the fan failure is declared and the test ends.
 *   3. Tach     fan on for 2 s more. A speed below the minimum declares the
 *               fan failure, and so does no speed at all: the tachometer is
 *               mandatory (finding PRB-51, see below).
 *   4. Loop     only with tachometer, the loop enabled and enough speed: the
 *               speed loop is closed for 2 s and the duty it needs is noted.
 *               Too much duty declares the blocked air outlet.
 *
 * Differences with the current firmware, all on purpose:
 *   - There, the heater and the lamp are switched on at the same time as the
 *     fan. Here the fan is tested alone; the heater and the lamp get their
 *     own tests with their steps (B2, B4).
 *   - There, the fan supply is cut for an instant between 2 and 3. Here the
 *     fan stays on through 2, 3 and 4.
 *   - The current is sampled by the sensors task (5 a second) instead of
 *     every 110 ms, so the 10-sample window takes 2 s instead of 1.1 s.
 *   - There, no speed at all means "a unit without tachometer": it is stored
 *     and, from then on, that unit has no speed loop and neither of the two
 *     fan alarms. A tachometer that breaks, or its wire, switches the
 *     watch of the fan off without a word (finding PRB-51). Every V19 board
 *     has a fan with tachometer, so here no speed is a fan failure and the
 *     unit is never taken as "without" (Pablo, 2026-12-22).
 *   - No current sample at all (the monitor does not answer) ends the test
 *     with the fan failure declared: the fan cannot be vouched for. The
 *     current firmware reads 0 A in that case and declares the same.
 */
#pragma once

#include <cstdint>

#include "fan_control.h"
#include "pid_v1.h"

inline constexpr float kFanTestMinA            = 0.03f; // FAN_CONSUMPTION_MIN
inline constexpr float kFanTestMaxA            = 0.8f;  // FAN_CONSUMPTION_MAX
inline constexpr float kFanTestStableRatio     = 0.1f;  // CURRENT_STABILIZE_THRESHOLD_RATIO
inline constexpr int kFanTestWindow            = 10;
inline constexpr int kFanTestOffsetSamples     = 3;
inline constexpr uint32_t kFanTestOffsetMaxMs  = 3000;
inline constexpr uint32_t kFanTestSettleMs     = 220;
inline constexpr uint32_t kFanTestCurrentMaxMs = 8000;  // CURRENT_STABILIZE_MAX_TIME_THERMAL
inline constexpr uint32_t kFanTestTachMs       = 2000;  // FAN_RPM_SETTLE_ITERATIONS x INTERVAL
inline constexpr uint32_t kFanTestLoopMs       = 2000;
// The same two limits the alarm checks use (alarm_detectors.h holds them
// equal with a static_assert).
inline constexpr double kFanTestMinRpm         = 3000.0; // FAN_MIN_RPM
inline constexpr double kFanTestBlockedDuty    = 220.0;  // FAN_DUTY_BLOCKED_THRESHOLD

enum class FanTestPhase : uint8_t { Idle, Offset, Current, Tach, Loop, Done };

struct FanTestInputs {
  uint32_t amps_seq; // changes with every new current sample
  float amps;        // last sample of the fan supply current
  double rpm;
};

// What the control task writes while the test runs.
struct FanTestDrive {
  bool running;
  uint32_t supply_duty;
  uint32_t ctl_duty;
};

struct FanTestReport {
  bool done;
  bool no_monitor;       // no current sample arrived
  bool current_low;
  bool current_high;
  bool feedback_decided; // step 3 was reached: the speed was looked at
  bool has_feedback;     // the tachometer gave a speed above zero
  bool rpm_low;          // below the minimum, or no speed at all (finding PRB-51)
  bool loop_checked;
  bool outlet_blocked;
  float offset_a;
  float amps;       // less the offset
  double rpm;       // at the end of step 3
  double loop_duty; // at the end of step 4

  // The fan failure is to be declared to the alarm system.
  bool fanFailure() const { return no_monitor || current_low || current_high || rpm_low; }
};

class FanSelfTest {
 public:
  FanSelfTest();

  // Starts (or restarts) the test. The fan must be off.
  void start(const FanSetup &stored, uint32_t now_ms);

  // One step. Call at the rate of the control task.
  FanTestDrive update(const FanTestInputs &in, uint32_t now_ms);

  bool running() const { return phase_ != FanTestPhase::Idle && phase_ != FanTestPhase::Done; }
  FanTestPhase phase() const { return phase_; }
  const FanTestReport &report() const { return report_; }

 private:
  void enter(FanTestPhase phase, uint32_t now_ms);
  void finish();
  FanTestDrive drive() const;

  FanTestPhase phase_ = FanTestPhase::Idle;
  FanSetup setup_     = {};
  FanTestReport report_ = {};
  uint32_t phase_ms_  = 0;
  uint32_t last_seq_  = 0;
  bool have_seq_      = false;
  int samples_        = 0;
  float sum_          = 0.0f;
  float window_[kFanTestWindow] = {};
  int over_max_       = 0;
  uint32_t ctl_duty_  = 0;
  PidV1 pid_;
};
