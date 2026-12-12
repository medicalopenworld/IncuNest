#include "alarm_detectors.h"

#include <cmath>

#include "modules/control/alarm_machine.h"
#include "modules/control/alarm_window.h"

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

void AlarmDetectors::reset() { *this = AlarmDetectors(); }

void AlarmDetectors::startStabilization(uint32_t now_ms, uint32_t remaining_min)
{
  const uint32_t already_min =
      (remaining_min < kAlarmStabilizationMin) ? (kAlarmStabilizationMin - remaining_min) : 0;
  window_start_ms_ = alarm_window_start(now_ms, minutesToMs(already_min));
}

uint32_t AlarmDetectors::stabilizationRemainingMs(uint32_t now_ms) const
{
  return alarm_window_remaining_ms(window_start_ms_, minutesToMs(kAlarmStabilizationMin), now_ms);
}

void AlarmDetectors::update(const AlarmInputs &in, uint32_t now_ms)
{
  checkThermalCutouts(in, now_ms);
  checkDeviations(in, now_ms);
  checkSensors(in, now_ms);
  checkSupply(in, now_ms);
  checkHmiLink(in, now_ms);
}

// Not gated by the state of the control nor by how old the reading is: a
// thermal cut-out is the last barrier.
void AlarmDetectors::checkThermalCutouts(const AlarmInputs &in, uint32_t now_ms)
{
  air_cutout_  = aboveWithHysteresis(air_cutout_, in.air_c, in.air_cutout_c, kAirCutoutHystC);
  skin_cutout_ = aboveWithHysteresis(skin_cutout_, in.skin_c, in.skin_cutout_c, kSkinCutoutHystC);
  alarm_machine_condition(ALARM_AIR_THERMAL_CUTOUT, air_cutout_, now_ms);
  alarm_machine_condition(ALARM_SKIN_THERMAL_CUTOUT, skin_cutout_, now_ms);
}

// Four directional conditions (mode x side) and the humidity. The two sides
// are treated differently on purpose (see security.cpp of the current
// firmware): the HIGH side cuts the heater, so it is always declared and only
// its announcement waits for the stabilisation window; the LOW side and the
// humidity govern nothing, so they are not evaluated at all during the window.
void AlarmDetectors::checkDeviations(const AlarmInputs &in, uint32_t now_ms)
{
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
  alarm_machine_condition(ALARM_AIR_TEMP_DEVIATION_HIGH, air_high_, now_ms);
  alarm_machine_condition(ALARM_SKIN_TEMP_DEVIATION_HIGH, skin_high_, now_ms);
  alarm_machine_condition(ALARM_AIR_TEMP_DEVIATION_LOW, air_low_, now_ms);
  alarm_machine_condition(ALARM_SKIN_TEMP_DEVIATION_LOW, skin_low_, now_ms);

  const float humidity_deviation = std::fabs(in.humidity_pct - in.desired_humidity_pct);
  humidity_ = in.humidity_control && steady &&
              aboveWithHysteresis(humidity_, humidity_deviation, kHumidityDeviationLimitPct,
                                  kHumidityDeviationHystPct);
  alarm_machine_condition(ALARM_HUMIDITY_DEVIATION, humidity_, now_ms);
}

// A sensor is stale when its last good reading is older than the limit. The
// age is counted from the LATER of that reading and the start of the periodic
// readings, so a sensor is not declared failed at start-up before it has had
// the chance to speak; and from the first look if neither exists yet.
//
// Two things the current firmware does not do, both about the 32-bit clock:
// once stale, the sensor stays stale until a NEW good reading arrives (there,
// a sensor dead for 49.7 days would look alive for 5 s when the clock wraps),
// and a reference that is not in the past yet is "not stale" instead of a
// huge age (there, a check at millisecond 0 would declare the fault).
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
  uint32_t reference = ok_ms;
  if (started_ms != 0 && static_cast<int32_t>(started_ms - reference) > 0) {
    reference = started_ms;
  }
  if (reference == 0) {
    if (!w->looked) {
      w->looked         = true;
      w->first_check_ms = now_ms;
    }
    reference = w->first_check_ms;
  }
  const uint32_t age = now_ms - reference;
  w->stale = static_cast<int32_t>(age) > 0 && age > limit_ms;
  return w->stale;
}

void AlarmDetectors::checkSensors(const AlarmInputs &in, uint32_t now_ms)
{
  alarm_machine_condition(
      ALARM_AIR_SENSOR_FAULT,
      stale(&air_watch_, in.air_ok_ms, in.sensors_started_ms, kAirSensorStaleMs, now_ms), now_ms);

  if (!in.temperature_control) {
    // Without temperature control the skin probe is not used: nothing to say.
    alarm_machine_condition(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE, false, now_ms);
    alarm_machine_condition(ALARM_SKIN_SENSOR_FAULT_AIR_MODE, false, now_ms);
    return;
  }
  const bool skin_stale =
      stale(&skin_watch_, in.skin_ok_ms, in.sensors_started_ms, kSkinSensorStaleMs, now_ms);
  if (in.skin_ok_ms != 0) {
    skin_probe_ever_read_ = true;
  }
  // 201.12.3.102: losing the probe that governs the loop is HIGH and cuts the
  // heater. In air mode the probe governs nothing: a probe that never read is
  // a probe that is not fitted (normal), and one that read and stopped is a
  // LOW priority fault. The condition of the other mode is always withdrawn,
  // or it would stay behind when the mode changes.
  if (in.skin_mode) {
    alarm_machine_condition(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE, skin_stale, now_ms);
    alarm_machine_condition(ALARM_SKIN_SENSOR_FAULT_AIR_MODE, false, now_ms);
  } else {
    alarm_machine_condition(ALARM_SKIN_SENSOR_FAULT_AIR_MODE, skin_stale && skin_probe_ever_read_,
                            now_ms);
    alarm_machine_condition(ALARM_SKIN_SENSOR_FAULT_SKIN_MODE, false, now_ms);
  }
}

void AlarmDetectors::checkSupply(const AlarmInputs &in, uint32_t now_ms)
{
  if ((now_ms - last_supply_check_ms_) <= kSupplyCheckPeriodMs) {
    return;
  }
  last_supply_check_ms_ = now_ms;
  const bool undervoltage = in.supply_monitor_present &&
                            in.system_voltage > kSupplyUndervoltageMinV &&
                            in.system_voltage < kSupplyUndervoltageMaxV;
  alarm_machine_condition(ALARM_SUPPLY_UNDERVOLTAGE, undervoltage, now_ms);
}

void AlarmDetectors::checkHmiLink(const AlarmInputs &in, uint32_t now_ms)
{
  if (!in.hmi_ever_seen) {
    // The board starts before the display: no link to lose yet. But the wait
    // ends: a board left without a display has to say so.
    alarm_machine_condition(ALARM_HMI_LINK_LOST, now_ms > kHmiLinkBootGraceMs, now_ms);
    return;
  }
  alarm_machine_condition(ALARM_HMI_LINK_LOST, (now_ms - in.hmi_last_line_ms) > kHmiLinkTimeoutMs,
                          now_ms);
}
