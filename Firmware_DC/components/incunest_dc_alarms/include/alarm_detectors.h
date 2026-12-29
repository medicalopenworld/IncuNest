/*
 * Alarm conditions of the motherBoard: thermal cut-outs, sensor faults,
 * deviation from the set point, supply undervoltage and link with the display
 * (step A5 of E1.2); fan failure and blocked air outlet (step B1).
 *
 * Port of the checks of security.cpp of the current firmware, with the same
 * thresholds and times, as pure logic: the caller gives the measurements and
 * the time, and the detectors declare each condition to alarm_machine.
 *
 * Mains interruption and low battery (block B5): the mains detector of the
 * current firmware (mains_detector.h) takes one sample for every reading the
 * sensors task hands over, and the low battery comes from the battery gauge.
 *
 * Conditions that are NOT declared here: heater fault and heater sensor fault
 * (the start-up test and the control of the heater declare them, B2),
 * SensorBoard and noise (not in E1.2).
 *
 * The phototherapy lamp fault (step B4) is decided by the control of the lamp
 * (phototherapy_control.h), which has the current and the timing; here it is
 * only passed on to alarm_machine.
 */
#pragma once

#include <cstdint>

#include "alarm_ids.h"
#include "fan_control.h"
#include "modules/control/fan_guard.h"
#include "modules/control/mains_detector.h"

// What the checks look at. The temperatures are the last good reading of each
// sensor, however old, and 0 only while it has never read
// (alarmHeldTemperature(), finding PRB-87). In the current firmware, and here
// until 2026-12-26, a sensor whose last reading failed read 0.
struct AlarmInputs {
  float air_c;
  // The second air sensor (the SHTC3, a different chip from the STS35 that
  // feeds the control), 0 when it has no fresh reading. Only the air cut-out
  // looks at it: a primary sensor stuck low takes the thermostat with it, and
  // the cut-out must not go with them (60601-2-19 201.15.4.2.1 aa), DIF-160).
  float air_redundant_c;
  float skin_c;
  float humidity_pct;
  uint32_t air_ok_ms;          // time of the last good reading, 0 if none yet
  uint32_t skin_ok_ms;
  uint32_t sensors_started_ms; // when the periodic readings started, 0 if not yet

  bool temperature_control;
  bool humidity_control;
  bool skin_mode; // the heater follows the skin probe (false: the air sensor)
  float desired_temperature_c;
  float desired_humidity_pct;
  float air_cutout_c;  // thermal cut-outs, already clamped (alarm_policy.h)
  float skin_cutout_c;

  bool supply_monitor_present; // the monitor of the system rail answered at start-up
  float system_voltage;

  bool hmi_ever_seen;
  uint32_t hmi_last_line_ms;

  // The fan, as its control publishes it (fan_control.h).
  bool fan_has_feedback; // the unit has a tachometer
  bool fan_pid_enabled;
  bool fan_commanded;
  bool fan_energised;    // commanded and not cut by an alarm
  bool fan_loop_closed;
  float fan_rpm;
  float fan_pid_output;  // duty the speed loop asks for

  // The lamp, as its control publishes it (phototherapy_control.h).
  bool lamp_fault; // ordered on, lit, and without current or without a reading

  // The mains, as the sensors task last read them (every 200 ms): the bit of
  // the charger and its CHRG_OK pin already combined. mains_samples counts
  // the readings; the detector takes one sample each time it changes.
  uint32_t mains_samples;
  bool mains_valid;   // some source answered
  bool mains_present;
  // The battery gauge says: discharging and at 10 % or less.
  bool battery_low;

  // The current monitor of the heater (second INA3221), from the sensors
  // task: lost after 10 failed readings in a row (2 s) and back with the
  // first good one; `heater_monitor_fails` counts every failed reading.
  bool heater_monitor_lost;
  uint32_t heater_monitor_fails;

  // The charger gives no valid reading of the mains for 30 s, or cannot be
  // configured (sensors task; finding PRB-07).
  bool charger_fault;
  // The humidity control has stopped the humidifier for an overload of its
  // connector, until it is switched off (humidifier_control.h; finding PRB-66).
  bool humidifier_tripped;
};

// --- Thresholds and times of the current firmware (security.cpp, board.h) ----

// Deviation from the set point. 1 degC in both modes: stricter than the 3 degC
// that 60601-2-19 201.15.4.2.1 dd) allows for air (decision of the current
// firmware, see security.cpp).
inline constexpr float kAirDeviationLimitC          = 1.0f;
inline constexpr float kSkinDeviationLimitC         = 1.0f;
inline constexpr float kTemperatureDeviationHystC   = 0.05f;
inline constexpr float kHumidityDeviationLimitPct   = 10.0f;
inline constexpr float kHumidityDeviationHystPct    = 5.0f;
// A thermal cut-out is declared above the limit and withdrawn below limit
// minus this.
inline constexpr float kAirCutoutHystC              = 0.5f;
inline constexpr float kSkinCutoutHystC             = 0.2f;
// The heater may come back by itself only once the air is at or below this
// (60601-2-19 201.15.4.2.1 aa): self-resetting between 34 and 39 C). With the
// 40 C cut-out and the 0.5 C above it went back at 39.5 C (DIF-158).
inline constexpr float kAirCutoutRearmMaxC          = 39.0f;

// The air temperature the cut-out judges: the higher of the two sensors.
inline float airCutoutTemperature(const AlarmInputs &in)
{
  return in.air_redundant_c > in.air_c ? in.air_redundant_c : in.air_c;
}
// A sensor with no good reading for this long has failed.
inline constexpr uint32_t kAirSensorStaleMs         = 5000;
inline constexpr uint32_t kSkinSensorStaleMs        = 5000;
// Stabilisation window after the therapy starts.
inline constexpr uint32_t kAlarmStabilizationMin    = 30;
// Undervoltage: system rail between these, looked at every kSupplyCheckPeriodMs.
inline constexpr float kSupplyUndervoltageMinV      = 0.0f;
inline constexpr float kSupplyUndervoltageMaxV      = 8.0f;
inline constexpr uint32_t kSupplyCheckPeriodMs      = 2000;
// Once found, the undervoltage stays until the rail has been at or above
// kSupplyRecoverV for kSupplyRecoverHoldMs without a break (finding PRB-47).
// The alarm sheds every load, and a supply that sagged under the load comes
// back up as soon as the load is gone: without this the unit would connect
// and shed again and again. 10 V is 2 V above the limit and well under the
// 11.9 V the rail keeps with the heater at 80 % (measured 2026-12-20). Without
// a reading there is no proof that the supply is back: it stays.
inline constexpr float kSupplyRecoverV              = 10.0f;
inline constexpr uint32_t kSupplyRecoverHoldMs      = 60000;
// The fault of the current monitor of the heater cuts the heater for as long
// as the monitor does not answer, and ends by itself once it has answered for
// kHeaterMonitorRecoverHoldMs without one failed reading (finding PRB-41;
// in the current firmware it lasts until the unit is switched off). The same
// minute as the undervoltage: an alarm that cuts the heater does not come and
// go with a loose connection.
inline constexpr uint32_t kHeaterMonitorRecoverHoldMs = 60000;
// Link with the display: silence that is too long, and how long a display
// that has never spoken is waited for after start-up.
inline constexpr uint32_t kHmiLinkTimeoutMs         = 5000;
inline constexpr uint32_t kHmiLinkBootGraceMs       = 15000;
// Fan failure: below the minimum speed for kFanFailureSustainMs in a row, once
// the spin-up (kFanSpinupGraceMs, fan_control.h) is over; withdrawn above the
// minimum plus the hysteresis. One low sample used to be enough, and the sag
// of the supply when the heater comes in made the alarm cycle (known issue 31
// of the current firmware).
inline constexpr double kFanMinRpm                  = 3000.0; // FAN_MIN_RPM
inline constexpr double kFanMinRpmHysteresis        = 300.0;  // FAN_MIN_RPM_HYSTERESIS
inline constexpr uint32_t kFanFailureSustainMs      = 5000;   // FAN_FAILURE_SUSTAIN_MS
// Blocked air outlet: the speed loop needs more than this duty to hold the
// target for kAirBlockedSustainMs; withdrawn at or below the threshold minus
// the hysteresis. Thresholds measured on one unit (docs/alarms.md section 9 of
// the current firmware): working duty 137 with the heater off, 187 with it on.
inline constexpr double kFanDutyBlockedThreshold    = 220.0;  // FAN_DUTY_BLOCKED_THRESHOLD
inline constexpr double kFanDutyBlockedHysteresis   = 20.0;   // FAN_DUTY_BLOCKED_HYSTERESIS
inline constexpr uint32_t kAirBlockedSustainMs      = 5000;   // AIR_BLOCKED_SUSTAIN_MS

// How far after "now" a stamp of another task is still taken as "just now".
// Far above any real delay between two tasks, far below the range of the
// clock.
inline constexpr uint32_t kAlarmStampAheadMaxMs     = 10000;

// Milliseconds from `stamp_ms` to `now_ms` on the 32-bit clock; 0 for a stamp
// up to kAlarmStampAheadMaxMs after now_ms.
uint32_t alarmStampAgeMs(uint32_t stamp_ms, uint32_t now_ms);

// A stamp kept from growing too old (finding PRB-134). The 32-bit clock wraps
// every 49.7 days: the stamp of something that stopped for good (a sensor
// that died, a display that went silent) is "just now" again one wrap later,
// for as long as the limit of whoever judges it. The owner of a stamp passes
// it through here every time it hands it out: once older than
// kAlarmStampOldMs it is moved forward to kAlarmStampKeptMs before now_ms,
// still far older than any limit, and it never comes near the wrap. 0
// ("never") and a stamp just after now_ms come back as they are.
inline constexpr uint32_t kAlarmStampOldMs          = 0x40000000u; // 12.4 days
inline constexpr uint32_t kAlarmStampKeptMs         = 0x20000000u; // 6.2 days
uint32_t alarmStampKeptPast(uint32_t stamp_ms, uint32_t now_ms);

// What the alarm checks judge from a temperature sensor (finding PRB-87): its
// last good reading, however old; 0 only while it has never read. A reading
// that fails is not a cold reading: passed as 0 it withdrew a thermal cut-out
// and the high deviation for as long as it lasted, and the heater came back.
// With no reading there is no proof that it is cooler: what was found stays
// as it was until a new good reading says otherwise. That the sensor stopped
// reading is told by its own alarm, kAirSensorStaleMs later.
inline float alarmHeldTemperature(float last_good_c, uint32_t ok_ms)
{
  return ok_ms != 0 ? last_good_c : 0.0f;
}

// The humidity is held only while it is fresh, and reads 0 after that, as
// before: no alarm says that the humidity alone stopped reading, and its
// deviation from the set point is the one that then speaks.
inline float alarmHeldHumidity(float last_good_pct, uint32_t ok_ms, uint32_t now_ms)
{
  return (ok_ms != 0 && alarmStampAgeMs(ok_ms, now_ms) <= kAirSensorStaleMs) ? last_good_pct : 0.0f;
}

class AlarmDetectors {
 public:
  // Start of a session: nothing present, the stabilisation window counting
  // from time 0 as after a cold start of the current firmware.
  void reset();

  // A start-up test found the fan failure (AlarmEngine::declare). The check
  // of the fan speed then leaves it alone while the fan is off, and
  // withdraws it only once it has seen the fan turn well (finding PRB-52).
  void testFoundFanFailure() { fan_test_failure_ = true; }

  // The therapy starts: the low side of the temperature deviation and the
  // humidity deviation are not evaluated, and the high side is not announced,
  // until `remaining_min` have gone by. The current firmware gives the whole
  // window (30 min) when actuation is switched on and 0 when it resumes a
  // therapy after a restart.
  //
  // The humidity has a window of its own (finding PRB-81): it also starts,
  // whole, every time the humidity control is switched on, whatever else was
  // running. In the current firmware the only window starts when the unit
  // goes from all off to something on, so switching the humidity on with the
  // temperature control already running raises the humidity alarm at once.
  // This call sets both, so that the bench can close them (`window=0`).
  //
  // A window that is over stays over (finding PRB-117): the 32-bit clock wraps
  // every 49.7 days, and a window told only by its start would open again
  // for 30 min then.
  void startStabilization(uint32_t now_ms, uint32_t remaining_min = kAlarmStabilizationMin);
  uint32_t stabilizationRemainingMs(uint32_t now_ms) const;
  uint32_t humidityStabilizationRemainingMs(uint32_t now_ms) const;

  // One pass of every check, in the order of securityCheck().
  void update(const AlarmInputs &in, uint32_t now_ms);

  // Conditions (one bit per AlarmId) that somebody else holds present, the
  // bench today: the checks do not withdraw them. Not touched by reset().
  void hold(uint32_t mask) { held_ = mask; }

  // The detector of the mains, for the bench: whether it is armed (mains seen
  // since start-up) and what it has confirmed.
  const MainsDetector &mainsDetector() const { return mains_; }

 private:
  void declare(AlarmId id, bool present, uint32_t now_ms) const;
  void checkThermalCutouts(const AlarmInputs &in, uint32_t now_ms);
  void checkDeviations(const AlarmInputs &in, uint32_t now_ms);
  void checkSensors(const AlarmInputs &in, uint32_t now_ms);
  void checkSupply(const AlarmInputs &in, uint32_t now_ms);
  void checkHmiLink(const AlarmInputs &in, uint32_t now_ms);
  void checkFanSpeed(const AlarmInputs &in, uint32_t now_ms);
  void checkAirOutlet(const AlarmInputs &in, uint32_t now_ms);
  void checkLamp(const AlarmInputs &in, uint32_t now_ms);
  void checkMains(const AlarmInputs &in, uint32_t now_ms);
  void checkBattery(const AlarmInputs &in, uint32_t now_ms);
  void checkHeaterMonitor(const AlarmInputs &in, uint32_t now_ms);
  void checkNotices(const AlarmInputs &in, uint32_t now_ms);
  struct StaleWatch {
    uint32_t last_ok_ms     = 0;
    uint32_t first_check_ms = 0;
    bool looked             = false;
    bool stale              = false;
    bool start_past         = false; // the start of the readings is older than the limit
  };
  bool stale(StaleWatch *w, uint32_t ok_ms, uint32_t started_ms, uint32_t limit_ms,
             uint32_t now_ms) const;

  struct Window {
    uint32_t start_ms = 0;
    bool open         = true; // false once it is over, for good
  };
  static void openWindow(Window *w, uint32_t now_ms, uint32_t remaining_min);
  static uint32_t windowRemainingMs(const Window &w, uint32_t now_ms);
  static void closeWindowWhenOver(Window *w, uint32_t now_ms);

  Window window_;                         // of the therapy
  Window humidity_window_;                // of the humidity control
  bool humidity_control_was_  = false;
  bool air_cutout_            = false;
  bool skin_cutout_           = false;
  bool air_high_              = false;
  bool air_low_               = false;
  bool skin_high_             = false;
  bool skin_low_              = false;
  bool humidity_              = false;
  bool skin_probe_ever_read_  = false;
  StaleWatch air_watch_;
  StaleWatch skin_watch_;
  // The link with the display (finding PRB-134): once lost it stays lost until
  // a NEW line arrives, and the wait of a board that never saw a display
  // ends once. Told only by the age of a stamp, both came back for some
  // seconds every time the 32-bit clock wrapped.
  bool hmi_lost_                 = false;
  uint32_t hmi_lost_stamp_       = 0; // the last line when the link was lost
  bool hmi_boot_grace_over_      = false;
  uint32_t last_supply_check_ms_ = 0;
  bool supply_low_               = false; // undervoltage found and not yet over
  bool supply_recovering_        = false; // the rail is back, the hold is running
  uint32_t supply_back_ms_       = 0;     // since when
  bool monitor_fault_            = false; // heater current monitor lost and not yet over
  bool monitor_recovering_       = false; // it answers again, the hold is running
  uint32_t monitor_back_ms_      = 0;     // since when, or since its last failed reading
  uint32_t monitor_fails_seen_   = 0;

  FanGuard fan_guard_           = {};
  bool fan_test_failure_        = false; // found by a start-up test, not yet disproved
  bool fan_was_commanded_       = false;
  uint32_t fan_commanded_ms_    = 0;
  bool duty_high_               = false; // the duty is above the threshold...
  uint32_t duty_high_since_ms_  = 0;     // ... since this moment
  // The blocked-outlet check has measured with the loop closed at least once:
  // from then on it is the authority on the condition (see checkAirOutlet()).
  bool outlet_observed_         = false;
  MainsDetector mains_          = MAINS_DETECTOR_INITIALIZER;
  uint32_t mains_samples_       = 0;     // the last reading sampled
  uint32_t held_                = 0;
};
