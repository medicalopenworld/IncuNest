/*
 * The humidifier of IncuNest-DC (step B3 of E1.2), as pure logic: no hardware
 * and no RTOS. Port of startPID(humidityPID), stopPID(humidityPID), the
 * humidity block of PIDHandler() (src/system/PID.cpp) and checkUsbFault()
 * (src/system/security.cpp) of the current firmware.
 *
 * The humidifier is on or off: the board switches the 5 V of its connector
 * (USB_EN, through a TPS2553). The power is given in time: a PID regulator on
 * the relative humidity gives, for every window of 5 s, how many milliseconds
 * the humidifier is on, from 0 to 95 % of the window.
 *
 *   1. Start: the integral gain is off, the window starts now.
 *   2. Every update: the integral gain is on while the humidity is within
 *      5 %RH of the set point, on either side, and off outside (what had
 *      built up stays); then the loop computes (every 200 ms).
 *      The window is moved on when its 5 s are over, and the humidifier is on
 *      while the output is not below the time gone by in the window.
 *   3. Stop: the loop goes to manual and the humidifier off.
 *   4. Overload: if the fault line of the connector is active while the
 *      humidifier is on, it goes off and the loop stops.
 *
 * Reproduced as it is today, on purpose:
 *   - The output keeps its last value when the control stops and seeds the
 *     next start.
 *
 * Differences with the current firmware, on purpose:
 *   - The integral gain (finding PRB-68): there its condition has one side only
 *     (below the set point it is always true) and the gain is never taken off
 *     again, so the integral term is at its top long before the set point is
 *     reached. Here it is as in the air loop of the heater (see 2). The gains
 *     are the same and have to be looked at again in a closed incubator.
 *   - `reading_valid`: without a recent reading of the humidity the humidifier
 *     is off and the loop neither starts nor computes. There, a failed reading
 *     of the air sensor writes 0 %RH and the humidifier goes to 95 % (finding
 *     PRB-65). The caller says what "recent" is.
 *   - `must_cut`: the humidifier is off while an alarm says so; the loop keeps
 *     computing. There no alarm stops the humidifier (finding PRB-05). Which
 *     alarms cut is the caller's business; with `must_cut` always false this
 *     is the current behaviour.
 *   - Numbers that are not numbers never reach the loop, and an output that is
 *     not a number is zero.
 *   - After an overload the control stays stopped until the humidity control
 *     is switched off and on again. There the humidity control is taken off
 *     and the next line of the display, about a second later, puts it back:
 *     the humidifier is tried again every second for as long as the overload
 *     lasts, with no alarm.
 *   - With an output of 0 the humidifier is not switched on for the first
 *     update of a window.
 *   - There the block runs every millisecond; here in every update().
 */
#pragma once

#include <cstdint>

#include "pid_v1.h"

// tasks/PID.h, main.h and system/PID.cpp of the current firmware.
inline constexpr double kHumidifierKp             = 200.0; // KP_HUMIDITY
inline constexpr double kHumidifierKi             = 2.0;   // KI_HUMIDITY
inline constexpr double kHumidifierKd             = 20.0;  // KD_HUMIDITY
inline constexpr double kHumidifierIntegralBand   = 5.0;   // AWO_HUMIDITY, %RH
inline constexpr uint32_t kHumidifierPidSampleMs  = 200;   // PID_HUMIDITY_SAMPLE_TIME
inline constexpr uint32_t kHumidifierWindowMs     = 5000;  // humidifierTimeCycle
inline constexpr uint32_t kHumidifierDutyMaxPct   = 95;    // HUMIDIFIER_DUTY_CYCLE_MAX
inline constexpr uint32_t kHumidifierDutyMinPct   = 0;     // HUMIDIFIER_DUTY_CYCLE_MIN
inline constexpr double kHumidifierOutputMaxMs =
    static_cast<double>(kHumidifierWindowMs * kHumidifierDutyMaxPct / 100u);
inline constexpr double kHumidifierOutputMinMs =
    static_cast<double>(kHumidifierWindowMs * kHumidifierDutyMinPct / 100u);

struct HumidifierInputs {
  bool control_on;     // the unit has the humidity control on
  double setpoint_pct; // %RH
  double humidity_pct; // %RH, the last reading
  bool reading_valid;  // that reading is recent enough to regulate with
  bool must_cut;       // an alarm stops the humidifier
  bool usb_fault;      // the fault line of the connector is active
};

struct HumidifierOutputs {
  bool on;              // what to write to the supply switch
  bool regulating;      // the loop is running
  bool cut;             // regulating, and an alarm holds the humidifier off
  bool no_reading;      // control on, and there is no reading to regulate with
  bool tripped;         // stopped by an overload, until the control is switched off
  bool trip_now;        // the overload was seen in this update
  double pid_output_ms; // on-time asked for each window
  uint32_t window_ms;   // time gone by in the present window
};

class HumidifierControl {
 public:
  HumidifierControl();

  // Call at a steady rate, well above the sample time of the loop.
  HumidifierOutputs update(const HumidifierInputs &in, uint32_t now_ms);


 private:
  void start(double input, uint32_t now_ms);

  PidV1 pid_;
  uint32_t window_start_ms_ = 0;
  bool was_on_              = false;
  bool tripped_             = false;
  bool ki_on_               = false;
};
