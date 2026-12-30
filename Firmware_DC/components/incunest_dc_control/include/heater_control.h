/*
 * The heater of the incubator (step B2 of E1.2), as pure logic: what to write
 * to its PWM output at each moment.
 *
 * Port of what drives the heater in the current firmware: startPID(),
 * stopPID(), heaterPowerConsumptionCheck(), heaterDutyForSupply() and the two
 * temperature branches of PIDHandler() (src/system/PID.cpp), plus the part of
 * the main loop that starts and stops the control with every line of the
 * display (src/main.cpp). Same gains, limits and order of operations.
 *
 * From the measurement to the output:
 *
 *   1. Two loops, air and skin, each a PidV1 with its own gains and a 4 s
 *      sample time. Both write the same output variable, as in the current
 *      firmware (`HeaterPIDOutput`).
 *   2. The integral term only works near the set point (a 2 degC band): each
 *      loop takes its integral gain away again when its temperature leaves
 *      the band, and what had built up stays. In the current firmware only
 *      the air loop does; the skin loop, once it has the gain, keeps it
 *      (finding PRB-56, corrected here).
 *   3. Current ramp: the top of the loop output (`ramp_max`) starts at 1 when
 *      the control starts and moves 3 counts for every 3 new samples of the
 *      reference current: up while the current is more than 1 A under the
 *      stored limit, down while it is over the limit. On the V18 and V19 the
 *      reference is the current of the whole system. With no new samples the
 *      top does not move. If it comes down to 0 the regulator keeps its last
 *      valid limits, 0..3 (it refuses 0..0, as PID_v1 does).
 *   4. Supply cap: the duty is clipped to what the present supply allows
 *      (heater_supply_limit.h): 100 % on the adapter, 50 % on a car socket,
 *      80 % on the battery. The caller gives the cap.
 *   5. Alarm gate: while an alarm cuts the heater the duty written is 0. The
 *      loops keep computing. When the cut ends the ramp starts again from 1,
 *      so the heater comes back gradually.
 *   6. The duty is truncated to an integer, as ledcWrite() does.
 *
 * With the control off both loops are stopped and the duty is 0.
 *
 * Reproduced on purpose, each with its finding:
 *   - PRB-58: the loop output keeps its last value when the control stops. It is
 *     not written anywhere while stopped; it only seeds the next start, which
 *     the ramp clips to 1.
 *
 * Differences with the current firmware, on purpose:
 *   - There, starting and stopping run once per line of the display (about
 *     once a second) and the rest every millisecond. Here everything runs in
 *     every update(), and the caller holds `control_on` from line to line.
 *   - A temperature that is not a number never reaches a loop: that loop does
 *     not compute and the duty is 0 for as long as it lasts. (The alarm of the
 *     failed sensor cuts the heater as well; this does not wait for it.) A
 *     loop is not started on such a reading either: it waits for the first
 *     one that is a number.
 *   - PRB-54, decided by Alex on 2026-12-14: only the loop of the mode in force
 *     runs. There, a change of mode with the control on starts the loop of the
 *     new mode and does NOT stop the other one: both compute, each with its
 *     own temperature and towards the same set point, and the heater gets the
 *     output of the last one to compute (seen on the bench: the duty jumping
 *     between 60 and 102 every 2 s). Here the change of mode stops the other
 *     loop and the new one comes in as after switching the control on, from
 *     the bottom of the ramp: what the unit does no longer depends on how the
 *     mode was reached.
 *
 * No hardware here. The control task (modules/actuators) adds what belongs to
 * the board: the heater only gets its duty while the common enable is up and
 * the fan is being driven.
 */
#pragma once

#include <cstdint>

#include "pid_v1.h"

// tasks/PID.h, main.h and config/board.h of the current firmware.
inline constexpr double kHeaterAirKp           = 150.0; // KP_AIR
inline constexpr double kHeaterAirKi           = 0.75;  // KI_AIR
inline constexpr double kHeaterAirKd           = 250.0; // KD_AIR
inline constexpr double kHeaterSkinKp          = 100.0; // KP_SKIN
inline constexpr double kHeaterSkinKi          = 0.5;   // KI_SKIN
inline constexpr double kHeaterSkinKd          = 250.0; // KD_SKIN
inline constexpr double kHeaterIntegralBandC   = 2.0;   // AWO_AIR, AWO_SKIN
inline constexpr uint32_t kHeaterPidSampleMs   = 4000;  // PID_TEMPERATURE_SAMPLE_TIME
inline constexpr int kHeaterPwmMax             = 255;   // HEATER_MAX_PWM, 8 bits
inline constexpr int kHeaterStartPwm           = 1;     // HEATER_START_PWM
inline constexpr int kHeaterRampStep           = 3;     // HEATER_POWER_FACTOR_INCREASE/DECREASE
inline constexpr int kHeaterRampSamples        = 3;     // HEATER_RAMP_SAMPLE_CYCLES
inline constexpr float kHeaterSafeMarginA      = 1.0f;  // HEATER_SAFE_MARGIN_AMPS

struct HeaterInputs {
  bool control_on;      // the unit has the temperature control on
  bool air_mode;        // the control regulates the air (true) or the skin (false)
  double setpoint_c;
  double air_c;
  double skin_c;
  bool must_cut;        // an alarm cuts the heater
  uint32_t current_seq; // changes with every new sample of the reference current
  float current_a;      // the reference current (that of the system)
  float max_amps;       // stored limit of that current
  uint32_t supply_cap;  // top duty the present supply allows, 0..255
};

struct HeaterOutputs {
  uint32_t duty;     // what to write to the heater, 0..255
  bool regulating;   // a temperature loop is running (never both)
  bool air_loop;
  bool skin_loop;
  bool cut;          // regulating, and an alarm holds the duty at 0
  bool capped;       // regulating, and the supply cap holds the duty down
  bool no_reading;   // control on, and the loop of the present mode has no temperature
  double pid_output; // output of the loops, before the cap and the gate
  int ramp_max;      // top of the loop output allowed by the current ramp
};

class HeaterControl {
 public:
  HeaterControl();

  // Call at a steady rate, well above the sample time of the loops.
  HeaterOutputs update(const HeaterInputs &in, uint32_t now_ms);

 private:
  void startLoop(bool air, double input);
  void applyRampLimit(void);
  void rampCheck(const HeaterInputs &in);

  PidV1 air_;
  PidV1 skin_;
  bool air_ki_on_     = false;
  bool skin_ki_on_    = false;
  double output_      = 0.0;           // HeaterPIDOutput: one variable for both loops
  int ramp_max_       = kHeaterPwmMax; // heaterSafeMAXPWM
  int ramp_samples_   = 0;
  uint32_t last_seq_  = 0;
  bool was_cut_       = false;
};
