#include "alarm_detectors.h"

#include <cmath>

#include "modules/control/alarm_machine.h"
#include "modules/control/alarm_window.h"
#include "fan_selftest.h"
// Last: its COMM_STATUS_* macros have the names of the enumerators of
// control_types.h, which must be read before.
#include "protocol.h"

// The start-up test of the fan judges with the same two limits.
static_assert(kFanTestMinRpm == kFanMinRpm, "fan_selftest.h and alarm_detectors.h disagree");
static_assert(kFanTestBlockedDuty == kFanDutyBlockedThreshold,
              "fan_selftest.h and alarm_detectors.h disagree");

namespace {

constexpr uint32_t minutesToMs(uint32_t minutes) { return minutes * 60u * 1000u; }

// Dead band: declared above `threshold`, withdrawn below `threshold -
// hysteresis`. Without it a condition would toggle on every sample near the
// limit, and with it the heater it cuts.
bool aboveWithHysteresis(bool was_present, float value, float threshold, float hysteresis)
{
  return was_present ? (value > threshold - hysteresis) : (value > threshold);
}

} // namespace

void AlarmDetectors::reset()
{
  const uint32_t held = held_;
  *this               = AlarmDetectors();
  held_               = held;
}

void AlarmDetectors::openWindow(Window *w, uint32_t now_ms, uint32_t remaining_min)
{
  const uint32_t already_min =
      (remaining_min < kAlarmStabilizationMin) ? (kAlarmStabilizationMin - remaining_min) : 0;
  w->start_ms = alarm_window_start(now_ms, minutesToMs(already_min));
  w->open     = true;
}

uint32_t AlarmDetectors::windowRemainingMs(const Window &w, uint32_t now_ms)
{
  return w.open ? alarm_window_remaining_ms(w.start_ms, minutesToMs(kAlarmStabilizationMin), now_ms)
                : 0u;
}

// Called on every pass, so a window is closed within one pass of being over,
// long before the clock can wrap.
void AlarmDetectors::closeWindowWhenOver(Window *w, uint32_t now_ms)
{
  if (w->open && windowRemainingMs(*w, now_ms) == 0u) {
    w->open = false;
  }
}

void AlarmDetectors::startStabilization(uint32_t now_ms, uint32_t remaining_min)
{
  openWindow(&window_, now_ms, remaining_min);
  openWindow(&humidity_window_, now_ms, remaining_min);
}

uint32_t AlarmDetectors::stabilizationRemainingMs(uint32_t now_ms) const
{
  return windowRemainingMs(window_, now_ms);
}

uint32_t AlarmDetectors::humidityStabilizationRemainingMs(uint32_t now_ms) const
{
  return windowRemainingMs(humidity_window_, now_ms);
}

// Every check tells the machine through here. A condition the bench holds
// present is never withdrawn by its check: withdrawn and declared again in
// every cycle, the machine saw a new alarm each time, so its audio pause was
// lost at once and one with an announce delay never got to sound.
void AlarmDetectors::declare(AlarmId id, bool present, uint32_t now_ms) const
{
  if (!present && (held_ & (1u << id)) != 0) {
    return;
  }
  alarm_machine_condition(id, present, now_ms);
}

void AlarmDetectors::update(const AlarmInputs &in, uint32_t now_ms)
{
  checkThermalCutouts(in, now_ms);
  checkDeviations(in, now_ms);
  checkSensors(in, now_ms);
  checkSupply(in, now_ms);
  checkFanSpeed(in, now_ms);
  checkAirOutlet(in, now_ms);
  checkLamp(in, now_ms);
  checkHmiLink(in, now_ms);
  checkMains(in, now_ms);
  checkBattery(in, now_ms);
  checkHeaterMonitor(in, now_ms);
  checkNotices(in, now_ms);
}

// Two technical notices of low priority, each decided elsewhere and only told
// here. In the current firmware neither shows anything on the screen: a
// silent charger is only published to the server (finding PRB-07), and an
// overloaded humidifier connector is only written to the log (finding PRB-66).
void AlarmDetectors::checkNotices(const AlarmInputs &in, uint32_t now_ms)
{
  declare(ALARM_CHARGER_FAULT, in.charger_fault, now_ms);
  declare(ALARM_HUMIDIFIER_OVERLOAD, in.humidifier_tripped, now_ms);
}

// The decision lives in mains_detector (incunest_dc_logic), with its own
// tests: two readings in a row without mains declare the interruption, ten in
// a row with mains withdraw it, and nothing is declared until the mains have
// been seen twice since start-up (a unit started on battery, or fed through
// the battery terminals, never alarms). A reading that is not valid changes
// nothing: an alarm already declared stays while the charger is blind.
//
// One sample per reading of the sensors task, not per cycle of the alarms:
// the counts above are readings 200 ms apart.
void AlarmDetectors::checkMains(const AlarmInputs &in, uint32_t now_ms)
{
  if (in.mains_samples != mains_samples_) {
    mains_samples_ = in.mains_samples;
    mains_detector_sample(&mains_, in.mains_valid, in.mains_present, now_ms);
  }
  declare(ALARM_MAINS_INTERRUPTION, mains_detector_condition(&mains_, now_ms), now_ms);
}

// Switched off with PROTO_BATT_ENABLED = 0, as in the current firmware: there
// are units fed with a 12 V adapter on the battery terminals, where the gauge
// sees a battery discharging without mains and would raise this in false.
void AlarmDetectors::checkBattery(const AlarmInputs &in, uint32_t now_ms)
{
  declare(ALARM_BATTERY_LOW, PROTO_BATT_ENABLED && in.battery_low, now_ms);
}

// Not gated by the state of the control nor by how old the reading is: a
// thermal cut-out is the last barrier.
void AlarmDetectors::checkThermalCutouts(const AlarmInputs &in, uint32_t now_ms)
{
  // Withdrawn below the limit minus the hysteresis, and never above 39 C.
  const float air_rearm_c = in.air_cutout_c - kAirCutoutHystC < kAirCutoutRearmMaxC
                                ? in.air_cutout_c - kAirCutoutHystC
                                : kAirCutoutRearmMaxC;
  air_cutout_ = aboveWithHysteresis(air_cutout_, airCutoutTemperature(in), in.air_cutout_c,
                                    in.air_cutout_c - air_rearm_c);
  skin_cutout_ = aboveWithHysteresis(skin_cutout_, in.skin_c, in.skin_cutout_c, kSkinCutoutHystC);
  declare(ALARM_AIR_THERMAL_CUTOUT, air_cutout_, now_ms);
  declare(ALARM_SKIN_THERMAL_CUTOUT, skin_cutout_, now_ms);
}

// Four directional conditions (mode x side) and the humidity. The two sides
// are treated differently on purpose (see security.cpp of the current
// firmware): the HIGH side cuts the heater, so it is always declared and only
// its announcement waits for the stabilisation window; the LOW side and the
// humidity govern nothing, so they are not evaluated at all during the window.
// The humidity waits for its own window, which starts again every time its
// control is switched on (finding PRB-81).
void AlarmDetectors::checkDeviations(const AlarmInputs &in, uint32_t now_ms)
{
  if (in.humidity_control && !humidity_control_was_) {
    openWindow(&humidity_window_, now_ms, kAlarmStabilizationMin);
  }
  humidity_control_was_ = in.humidity_control;
  closeWindowWhenOver(&window_, now_ms);
  closeWindowWhenOver(&humidity_window_, now_ms);

  const bool air_mode    = !in.skin_mode;
  const bool controlling = in.temperature_control;
  const bool steady      = (stabilizationRemainingMs(now_ms) == 0u);

  const float measured  = air_mode ? in.air_c : in.skin_c;
  const float deviation = measured - in.desired_temperature_c;
  const float limit     = air_mode ? kAirDeviationLimitC : kSkinDeviationLimitC;

  const bool air_high_was  = air_high_;
  const bool skin_high_was = skin_high_;

  air_high_ = controlling && air_mode &&
              aboveWithHysteresis(air_high_, deviation, limit, kTemperatureDeviationHystC);
  air_low_ = controlling && air_mode && steady &&
             aboveWithHysteresis(air_low_, -deviation, limit, kTemperatureDeviationHystC);
  skin_high_ = controlling && !air_mode &&
               aboveWithHysteresis(skin_high_, deviation, limit, kTemperatureDeviationHystC);
  skin_low_ = controlling && !air_mode && steady &&
              aboveWithHysteresis(skin_low_, -deviation, limit, kTemperatureDeviationHystC);

  // The announcement delay is set on the rising edge: what is left of the
  // window at that moment. The condition (and its heater cut) is immediate.
  if (air_high_ && !air_high_was) {
    alarm_machine_set_announce_delay(ALARM_AIR_TEMP_DEVIATION_HIGH,
                                     stabilizationRemainingMs(now_ms));
  }
  if (skin_high_ && !skin_high_was) {
    alarm_machine_set_announce_delay(ALARM_SKIN_TEMP_DEVIATION_HIGH,
                                     stabilizationRemainingMs(now_ms));
  }
  declare(ALARM_AIR_TEMP_DEVIATION_HIGH, air_high_, now_ms);
  declare(ALARM_SKIN_TEMP_DEVIATION_HIGH, skin_high_, now_ms);
  declare(ALARM_AIR_TEMP_DEVIATION_LOW, air_low_, now_ms);
  declare(ALARM_SKIN_TEMP_DEVIATION_LOW, skin_low_, now_ms);

  const float humidity_deviation = std::fabs(in.humidity_pct - in.desired_humidity_pct);
  const bool humidity_steady = (humidityStabilizationRemainingMs(now_ms) == 0u);
  humidity_ = in.humidity_control && humidity_steady &&
              aboveWithHysteresis(humidity_, humidity_deviation, kHumidityDeviationLimitPct,
                                  kHumidityDeviationHystPct);
  declare(ALARM_HUMIDITY_DEVIATION, humidity_, now_ms);
}

// Age of a stamp of the 32-bit clock. The stamps come from other tasks, which
// may run between the moment the caller read `now_ms` and the moment it read
// the stamp: the stamp is then a few milliseconds AFTER now_ms. That is "just
// now", not 49.7 days ago.
uint32_t alarmStampAgeMs(uint32_t stamp_ms, uint32_t now_ms)
{
  const uint32_t age = now_ms - stamp_ms;
  return (age > UINT32_MAX - kAlarmStampAheadMaxMs) ? 0u : age;
}

uint32_t alarmStampKeptPast(uint32_t stamp_ms, uint32_t now_ms)
{
  if (stamp_ms == 0 || alarmStampAgeMs(stamp_ms, now_ms) <= kAlarmStampOldMs) {
    return stamp_ms;
  }
  const uint32_t kept = now_ms - kAlarmStampKeptMs;
  return (kept != 0) ? kept : 1u; // 0 means "never"
}

// A sensor is stale when its last good reading is older than the limit. The
// age is counted from the LATER of that reading and the start of the periodic
// readings, so a sensor is not declared failed at start-up before it has had
// the chance to speak; and from the first look if neither exists yet.
//
// Three things the current firmware does not do, all about the 32-bit clock:
//   - once stale, the sensor stays stale until a NEW good reading arrives
//     (there, a sensor dead for 49.7 days would look alive for 5 s when the
//     clock wraps);
//   - a stamp that is not in the past yet is "just now" instead of a huge age
//     (there, a check at millisecond 0 would declare the fault);
//   - which of the two stamps is the later one is decided by their ages, and
//     the start of the readings, which is a fixed stamp, is not looked at
//     again once it is older than the limit. Subtracting one stamp from the
//     other only works while they are less than 2^31 ms apart: 24.9 days after
//     start-up the start passed for the later of the two, its age for "not in
//     the past yet", and no sensor was declared failed until the clock wrapped
//     25 days later.
bool AlarmDetectors::stale(StaleWatch *w, uint32_t ok_ms, uint32_t started_ms, uint32_t limit_ms,
                           uint32_t now_ms) const
{
  if (ok_ms != w->last_ok_ms) {
    w->last_ok_ms = ok_ms;
    w->stale      = false;
  }
  if (w->stale) {
    return true;
  }
  if (started_ms != 0 && !w->start_past && alarmStampAgeMs(started_ms, now_ms) > limit_ms) {
    w->start_past = true;
  }
  const bool in_grace = started_ms != 0 && !w->start_past;
  uint32_t age        = 0;
  if (ok_ms != 0) {
    age = alarmStampAgeMs(ok_ms, now_ms);
    if (in_grace && alarmStampAgeMs(started_ms, now_ms) < age) {
      age = alarmStampAgeMs(started_ms, now_ms);
    }
  } else if (in_grace) {
    age = alarmStampAgeMs(started_ms, now_ms);
  } else if (started_ms != 0) {
    age = limit_ms + 1u; // the readings started long ago and none was good
  } else {
    if (!w->looked) {
      w->looked         = true;
      w->first_check_ms = now_ms;
    }
    age = alarmStampAgeMs(w->first_check_ms, now_ms);
  }
  w->stale = age > limit_ms;
  return w->stale;
}

void AlarmDetectors::checkSensors(const AlarmInputs &in, uint32_t now_ms)
{
  declare(
      ALARM_AIR_SENSOR_FAULT,
      stale(&air_watch_, in.air_ok_ms, in.sensors_started_ms, kAirSensorStaleMs, now_ms), now_ms);

  // The probe is watched all the time, whether it is used or not: a watch that
  // only looked with the control on would have to judge stamps of any age.
  const bool skin_stale =
      stale(&skin_watch_, in.skin_ok_ms, in.sensors_started_ms, kSkinSensorStaleMs, now_ms);
  if (!in.temperature_control) {
    // Without temperature control the skin probe is not used: nothing to say.
    declare(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE, false, now_ms);
    declare(ALARM_SKIN_SENSOR_FAULT_AIR_MODE, false, now_ms);
    return;
  }
  if (in.skin_ok_ms != 0) {
    skin_probe_ever_read_ = true;
  }
  // 201.12.3.102: losing the probe that governs the loop is HIGH and cuts the
  // heater. In air mode the probe governs nothing: a probe that never read is
  // a probe that is not fitted (normal), and one that read and stopped is a
  // LOW priority fault. The condition of the other mode is always withdrawn,
  // or it would stay behind when the mode changes.
  if (in.skin_mode) {
    declare(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE, skin_stale, now_ms);
    declare(ALARM_SKIN_SENSOR_FAULT_AIR_MODE, false, now_ms);
  } else {
    declare(ALARM_SKIN_SENSOR_FAULT_AIR_MODE, skin_stale && skin_probe_ever_read_,
                            now_ms);
    declare(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE, false, now_ms);
  }
}

void AlarmDetectors::checkSupply(const AlarmInputs &in, uint32_t now_ms)
{
  if ((now_ms - last_supply_check_ms_) <= kSupplyCheckPeriodMs) {
    return;
  }
  last_supply_check_ms_ = now_ms;
  const bool readable = in.supply_monitor_present &&
                        in.system_voltage > kSupplyUndervoltageMinV;
  if (readable && in.system_voltage < kSupplyUndervoltageMaxV) {
    supply_low_        = true;
    supply_recovering_ = false;
  } else if (supply_low_) {
    // Found before: it ends only after the rail has been back for a while
    // without a break (finding PRB-47).
    if (!readable || in.system_voltage < kSupplyRecoverV) {
      supply_recovering_ = false;
    } else if (!supply_recovering_) {
      supply_recovering_ = true;
      supply_back_ms_    = now_ms;
    } else if ((now_ms - supply_back_ms_) >= kSupplyRecoverHoldMs) {
      supply_low_        = false;
      supply_recovering_ = false;
    }
  }
  declare(ALARM_SUPPLY_UNDERVOLTAGE, supply_low_, now_ms);
}

// The current monitor of the heater (finding PRB-41). Present while it is lost.
// Once it answers again the alarm waits for kHeaterMonitorRecoverHoldMs of
// readings with none failed: each failed one starts the wait again.
void AlarmDetectors::checkHeaterMonitor(const AlarmInputs &in, uint32_t now_ms)
{
  const bool failed_again = in.heater_monitor_fails != monitor_fails_seen_;
  monitor_fails_seen_     = in.heater_monitor_fails;
  if (in.heater_monitor_lost) {
    monitor_fault_      = true;
    monitor_recovering_ = false;
  } else if (monitor_fault_) {
    if (failed_again || !monitor_recovering_) {
      monitor_recovering_ = true;
      monitor_back_ms_    = now_ms;
    } else if ((now_ms - monitor_back_ms_) >= kHeaterMonitorRecoverHoldMs) {
      monitor_fault_      = false;
      monitor_recovering_ = false;
    }
  }
  declare(ALARM_HEATER_SENSOR_FAULT, monitor_fault_, now_ms);
}

void AlarmDetectors::checkHmiLink(const AlarmInputs &in, uint32_t now_ms)
{
  if (!in.hmi_ever_seen) {
    // The board starts before the display: no link to lose yet. But the wait
    // ends: a board left without a display has to say so.
    // Once: `now_ms` is small again every time the clock wraps (PRB-134).
    if (now_ms > kHmiLinkBootGraceMs) {
      hmi_boot_grace_over_ = true;
    }
    declare(ALARM_HMI_LINK_LOST, hmi_boot_grace_over_, now_ms);
    return;
  }
  // A lost link stays lost until a new line arrives (finding PRB-134): after
  // 49.7 days of silence the age of the last line is small again.
  if (hmi_lost_ && in.hmi_last_line_ms != hmi_lost_stamp_) {
    hmi_lost_ = false;
  }
  // The link task stamps each line with its own reading of the clock, which
  // can be a moment after `now_ms`: that line is not 49.7 days old.
  if (!hmi_lost_ && alarmStampAgeMs(in.hmi_last_line_ms, now_ms) > kHmiLinkTimeoutMs) {
    hmi_lost_       = true;
    hmi_lost_stamp_ = in.hmi_last_line_ms;
  }
  declare(ALARM_HMI_LINK_LOST, hmi_lost_, now_ms);
}

// The decision lives in fan_guard (incunest_dc_logic), with its own tests.
// It judges the fan that is ENERGISED, not the one that is ordered: with an
// alarm cutting it, the speed is 0 by construction and says nothing.
void AlarmDetectors::checkFanSpeed(const AlarmInputs &in, uint32_t now_ms)
{
  static const FanGuardConfig cfg = {kFanMinRpm, kFanMinRpmHysteresis, kFanSpinupGraceMs,
                                     kFanFailureSustainMs};
  switch (fan_guard_update(&fan_guard_, &cfg, in.fan_has_feedback, in.fan_energised,
                           static_cast<double>(in.fan_rpm), now_ms)) {
    case FAN_GUARD_PRESENT:
      declare(ALARM_FAN_FAILURE, true, now_ms);
      break;
    case FAN_GUARD_ABSENT:
      // The guard withdraws the failure of a fan that is off, so that an old
      // one of its own does not stay for ever. What a start-up test found is
      // another matter (finding PRB-52): the fan is off as soon as that test
      // ends, and withdrawing here threw its result away in one cycle. That
      // one goes only when the fan, energised and past its spin-up, turns
      // well.
      if (fan_test_failure_ &&
          (!in.fan_energised ||
           static_cast<double>(in.fan_rpm) < kFanMinRpm + kFanMinRpmHysteresis)) {
        break;
      }
      fan_test_failure_ = false;
      declare(ALARM_FAN_FAILURE, false, now_ms);
      break;
    case FAN_GUARD_SILENT:
    default:
      break; // spinning up, or no tachometer: nothing to say
  }
}

// The debounce (5 s) and the hysteresis are in photo_fault, run by the control
// of the lamp once a second; this only hands its result over, in every cycle.
// A lamp that is off, settling or held off by an alarm has no fault.
void AlarmDetectors::checkLamp(const AlarmInputs &in, uint32_t now_ms)
{
  declare(ALARM_PHOTO_LAMP_FAULT, in.lamp_fault, now_ms);
}

// A blocked outlet shows as the speed loop needing far more duty than usual to
// hold its target. It can only be seen with the loop closed, the fan ordered
// and the spin-up over.
//
// Every early return WITHDRAWS the condition, because the machine keeps it
// present until somebody declares false: without that, disabling the loop with
// the alarm up left the heater cut for good. But only once this check has
// really measured (outlet_observed_): before that, the only declaration there
// is comes from the start-up test, which measures the duty and then leaves the
// loop open, and the first pass here would throw its result away. The
// exception is a disabled loop: this check will never measure, so the honest
// statement is that no blockage can be seen.
void AlarmDetectors::checkAirOutlet(const AlarmInputs &in, uint32_t now_ms)
{
  if (!in.fan_loop_closed) {
    duty_high_ = false;
    if (outlet_observed_ || !in.fan_pid_enabled) {
      declare(ALARM_AIR_OUTLET_BLOCKED, false, now_ms);
    }
    return;
  }
  if (alarm_machine_state(ALARM_FAN_FAILURE) != ALARM_STATE_INACTIVE) {
    // A fan that does not turn is already reported: not this as well.
    duty_high_ = false;
    if (outlet_observed_) {
      declare(ALARM_AIR_OUTLET_BLOCKED, false, now_ms);
    }
    return;
  }
  if (in.fan_commanded && !fan_was_commanded_) {
    fan_commanded_ms_ = now_ms;
  }
  fan_was_commanded_ = in.fan_commanded;
  if (!in.fan_commanded ||
      static_cast<uint32_t>(now_ms - fan_commanded_ms_) < kFanSpinupGraceMs) {
    duty_high_ = false;
    if (outlet_observed_) {
      declare(ALARM_AIR_OUTLET_BLOCKED, false, now_ms);
    }
    return;
  }

  outlet_observed_ = true;
  const double duty = static_cast<double>(in.fan_pid_output);
  if (duty > kFanDutyBlockedThreshold) {
    // Sustained: the heater coming in, or a recovery of the set point, raise
    // the duty for a moment while the loop compensates.
    if (!duty_high_) {
      duty_high_          = true;
      duty_high_since_ms_ = now_ms;
    }
    if (static_cast<uint32_t>(now_ms - duty_high_since_ms_) >= kAirBlockedSustainMs) {
      declare(ALARM_AIR_OUTLET_BLOCKED, true, now_ms);
    }
  } else {
    duty_high_ = false;
    if (duty <= kFanDutyBlockedThreshold - kFanDutyBlockedHysteresis) {
      declare(ALARM_AIR_OUTLET_BLOCKED, false, now_ms);
    }
  }
}