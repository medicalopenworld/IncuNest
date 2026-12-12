/*
 * Start-up test of the heater (step B2 of E1.2): the heater part of
 * actuatorsTest() of the current firmware (src/system/initHardware.cpp), as a
 * state machine that the control task steps. No hardware here.
 *
 *   1. Offset   heater at zero, with the common enable up and the fan
 *               running: what the monitor of the heater reads before it is
 *               switched on.
 *   2. Current  heater at full duty. Its current, less the offset, must
 *               settle between 1.5 and 13 A. Below: no heater, or its wiring
 *               or its switch is open. Above: short circuit. Either way the
 *               heater fault is to be declared, and that alarm stays until the
 *               unit is switched off.
 *
 * The heater is at full power only for as long as step 2 lasts: 2.2 s if the
 * current settles at once, 8 s at most, 0.6 s with a short circuit.
 *
 * Differences with the current firmware, all on purpose:
 *   - There, heater, lamp and fan are switched on together. Here the fan is
 *     tested first (fan_selftest.h) and keeps running; the control task only
 *     starts this test if the fan passed, so the heater is never at full
 *     power without air.
 *   - The current is sampled by the sensors task (5 a second) instead of
 *     every 110 ms, so the 10-sample window takes 2 s instead of 1.1 s.
 *   - No current sample at all (the monitor does not answer) ends the test
 *     with the heater fault to be declared: the heater cannot be vouched
 *     for. The current firmware reads 0 A in that case and declares the same.
 *   - `stop` (an alarm that cuts the heater, or the fan no longer driven)
 *     ends the test at once with the heater off and nothing declared.
 *
 * As in the current firmware, the supply cap (heater_supply_limit.h) does not
 * apply to this test: the heater must show the current it really takes.
 */
#pragma once

#include <cstdint>

inline constexpr float kHeaterTestMinA            = 1.5f;  // HEATER_CONSUMPTION_MIN
inline constexpr float kHeaterTestMaxA            = 13.0f; // HEATER_CONSUMPTION_MAX
inline constexpr float kHeaterTestStableRatio     = 0.1f;  // CURRENT_STABILIZE_THRESHOLD_RATIO
inline constexpr uint32_t kHeaterTestDuty         = 255;   // PWM_MAX_VALUE
inline constexpr int kHeaterTestWindow            = 10;
inline constexpr int kHeaterTestOffsetSamples     = 3;
inline constexpr uint32_t kHeaterTestOffsetMaxMs  = 3000;
inline constexpr uint32_t kHeaterTestSettleMs     = 220;
inline constexpr uint32_t kHeaterTestCurrentMaxMs = 8000;  // CURRENT_STABILIZE_MAX_TIME_THERMAL

enum class HeaterTestPhase : uint8_t { Idle, Offset, Current, Done };

struct HeaterTestInputs {
  uint32_t amps_seq; // changes with every new sample of the heater current
  float amps;        // last sample
  bool stop;         // the heater may not be on: the test ends
};

struct HeaterTestReport {
  bool done;
  bool stopped;      // ended by `stop`: the heater was not judged
  bool no_monitor;   // no current sample arrived
  bool current_low;
  bool current_high;
  float offset_a;
  float amps;        // less the offset
  uint32_t on_ms;    // time the heater was at full duty

  // The heater fault is to be declared to the alarm system.
  bool heaterFault() const { return no_monitor || current_low || current_high; }
  bool passed() const { return done && !stopped && !heaterFault(); }
};

class HeaterSelfTest {
 public:
  // Starts (or restarts) the test. The heater must be off and the fan running.
  void start(uint32_t now_ms);

  // One step. Returns the duty to write to the heater (0 once it has ended).
  // Call at the rate of the control task.
  uint32_t update(const HeaterTestInputs &in, uint32_t now_ms);

  bool running() const { return phase_ == HeaterTestPhase::Offset || phase_ == HeaterTestPhase::Current; }
  HeaterTestPhase phase() const { return phase_; }
  const HeaterTestReport &report() const { return report_; }

 private:
  void enter(HeaterTestPhase phase, uint32_t now_ms);
  void finish(uint32_t now_ms);

  HeaterTestPhase phase_   = HeaterTestPhase::Idle;
  HeaterTestReport report_ = {};
  uint32_t phase_ms_       = 0;
  uint32_t last_seq_       = 0;
  bool have_seq_           = false;
  int samples_             = 0;
  float sum_               = 0.0f;
  float window_[kHeaterTestWindow] = {};
  int over_max_            = 0;
};
