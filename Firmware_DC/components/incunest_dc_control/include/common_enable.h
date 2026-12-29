/*
 * The common enable of the actuators (ACTUATORS_EN, the switch Q1 ahead of the
 * fan, the heater, the lamp and the humidifier), as pure logic: no hardware
 * and no RTOS. It is the last thing that stops a load whose own switch failed,
 * and three safety requirements end in this one decision (SWR-01, SWR-02 and
 * SWR-06 of docs/seguridad_software.md). Until the review of 2026-12-26 it was
 * an expression inside the control task, seen only on the bench.
 *
 * Up while the fan is ordered (as turnFans() of the current firmware, which
 * does not look at the alarms) or under its start-up test, and only if:
 *   - the heater pin and the lamp pin read low whenever they should be (read
 *     back from the pad, not from what was last written);
 *   - no heater was found taking current while ordered off (SWR-01);
 *   - the stored lock of that fault does not hold it (SWR-06, heater_lock.h);
 *   - the alarms do not cut the fan (SWR-02: undervoltage above all). A
 *     four-wire fan keeps turning with its speed input at 0, so only the
 *     enable stops it, and it sheds every other load at the same stroke. The
 *     start-up test of the fan keeps the fan to itself, as it always did;
 *   - the output of the fan is usable, the read-back works and the unit is not
 *     shutting down.
 */
#pragma once

struct CommonEnableInputs {
  bool fan_commanded;    // the fan control orders the fan
  bool fan_testing;      // the start-up test of the fan is running
  bool heater_pin_stuck; // the heater pin reads high while written low
  bool lamp_pin_stuck;   // the same for the lamp pin
  bool heater_stuck;     // SWR-01: the heater takes current while ordered off
  bool lock_holds;       // SWR-06: HeaterLock::holdsEnable()
  bool fan_must_cut;     // SWR-02: an alarm cuts the fan
  bool fan_pwm_ready;
  bool readback_ok;
  bool shutting_down;
};

struct CommonEnableDecision {
  bool wanted;    // somebody needs the enable
  bool interlock; // wanted, and held down by a pin that is stuck
  bool shed;      // held down because the alarms cut the fan
  bool enable;    // what is written to the pin
};

inline CommonEnableDecision commonEnableDecide(const CommonEnableInputs &in)
{
  CommonEnableDecision d = {};
  d.wanted    = in.fan_commanded || in.fan_testing;
  d.interlock = d.wanted && (in.lamp_pin_stuck || in.heater_pin_stuck);
  d.shed      = in.fan_must_cut && !in.fan_testing;
  d.enable    = d.wanted && !d.interlock && !in.heater_stuck && !in.lock_holds && !d.shed &&
                in.fan_pwm_ready && in.readback_ok && !in.shutting_down;
  return d;
}
