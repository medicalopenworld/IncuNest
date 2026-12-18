#include "tb_telemetry.h"

#include <cmath>

#include "alarm_ids.h"
#include "config/telemetry_keys.h"
#include "json_out.h"

const char *tbAlarmKey(unsigned alarm_id)
{
  switch (alarm_id) {
    case ALARM_AIR_THERMAL_CUTOUT:          return ALARM_AIR_THERMAL_CUTOUT_KEY;
    case ALARM_SKIN_THERMAL_CUTOUT:         return ALARM_SKIN_THERMAL_CUTOUT_KEY;
    case ALARM_AIR_SENSOR_FAULT:            return ALARM_AIR_SENSOR_FAULT_KEY;
    case ALARM_SKIN_SENSOR_FAULT_SKIN_MODE: return ALARM_SKIN_SENSOR_FAULT_SKIN_MODE_KEY;
    case ALARM_FAN_FAILURE:                 return ALARM_FAN_FAILURE_KEY;
    case ALARM_AIR_OUTLET_BLOCKED:          return ALARM_AIR_OUTLET_BLOCKED_KEY;
    case ALARM_MAINS_INTERRUPTION:          return ALARM_MAINS_INTERRUPTION_KEY;
    case ALARM_AIR_TEMP_DEVIATION_HIGH:     return ALARM_AIR_TEMP_DEVIATION_HIGH_KEY;
    case ALARM_AIR_TEMP_DEVIATION_LOW:      return ALARM_AIR_TEMP_DEVIATION_LOW_KEY;
    case ALARM_SKIN_TEMP_DEVIATION_HIGH:    return ALARM_SKIN_TEMP_DEVIATION_HIGH_KEY;
    case ALARM_SKIN_TEMP_DEVIATION_LOW:     return ALARM_SKIN_TEMP_DEVIATION_LOW_KEY;
    case ALARM_HEATER_FAULT:                return ALARM_HEATER_FAULT_KEY;
    case ALARM_SUPPLY_UNDERVOLTAGE:         return ALARM_SUPPLY_UNDERVOLTAGE_KEY;
    case ALARM_HMI_LINK_LOST:               return ALARM_HMI_LINK_LOST_KEY;
    case ALARM_SKIN_SENSOR_FAULT_AIR_MODE:  return ALARM_SKIN_SENSOR_FAULT_AIR_MODE_KEY;
    case ALARM_HUMIDITY_DEVIATION:          return ALARM_HUMIDITY_DEVIATION_KEY;
    case ALARM_HEATER_SENSOR_FAULT:         return ALARM_HEATER_SENSOR_FAULT_KEY;
    case ALARM_SENSORBOARD_LINK_LOST:       return ALARM_SENSORBOARD_LINK_LOST_KEY;
    case ALARM_SENSORBOARD_DOOR_FAULT:      return ALARM_SENSORBOARD_DOOR_FAULT_KEY;
    case ALARM_PHOTO_LAMP_FAULT:            return ALARM_PHOTO_LAMP_FAULT_KEY;
    case ALARM_BATTERY_LOW:                 return ALARM_BATTERY_LOW_KEY;
    case ALARM_NOISE_HIGH:                  return ALARM_NOISE_HIGH_KEY;
    default:                                return nullptr;
  }
}

namespace {

// Alarms: true while signalled, in every message; false once, in the first
// message after it cleared. Returns the mask reported as true.
uint32_t addAlarms(JsonOut &out, uint32_t active, uint32_t reported)
{
  uint32_t now_true = 0;
  for (unsigned id = ALARM_NONE + 1; id < ALARM_COUNT; id++) {
    const char *key = tbAlarmKey(id);
    if (key == nullptr) {
      continue;
    }
    const uint32_t bit = 1u << id;
    if ((active & bit) != 0) {
      out.boolean(key, true);
      now_true |= bit;
    } else if ((reported & bit) != 0) {
      out.boolean(key, false);
    }
  }
  return now_true;
}

} // namespace

size_t tbBuildTelemetry(const TbPeriodicInput &in, const TbTelemetryState &state,
                        TbTelemetryState *next, char *out, size_t len)
{
  TbTelemetryState after = state;
  JsonOut j(out, len);

  after.alarms_reported = addAlarms(j, in.alarms, state.alarms_reported);

  j.number(SKIN_TEMPERATURE_KEY, in.skin_c, kTbDecimals);
  j.number(AIR_TEMPERATURE_KEY, in.air_c, kTbDecimals);
  j.number(AIR_TEMPERATURE_REDUNDANT_KEY, in.air_redundant_c, kTbDecimals);
  if (std::isfinite(in.ambient_c) && std::isfinite(in.ambient_rh_pct)) {
    j.number(AMBIENT_TEMPERATURE_KEY, in.ambient_c, kTbDecimals);
    j.number(HUMIDITY_AMBIENT_KEY, in.ambient_rh_pct, kTbDecimals);
  }
  // Explicit false as well as true: a time series cannot rebuild an "off"
  // from a missing key.
  j.boolean(PHOTOTHERAPY_ACTIVE_KEY, in.phototherapy);
  j.boolean(HUMIDIFIER_ACTIVE_KEY, in.humidity_control);
  j.number(HUMIDITY_ROOM_KEY, in.humidity_pct, kTbDecimals);
  j.number(SYSTEM_CURRENT_KEY, in.system_a, kTbDecimals);
  j.number(SYSTEM_VOLTAGE_KEY, in.system_v, kTbDecimals);
  j.number(V5_CURRENT_KEY, in.v5_a, kTbDecimals);
  j.number(V5_VOLTAGE_KEY, in.v5_v, kTbDecimals);

  if (in.temperature_control || in.humidity_control) {
    j.number(FAN_CURRENT_KEY, in.fan_a, kTbDecimals);
    j.number(CONTROL_ACTIVE_TIME_KEY, in.control_h, kTbDecimals);
    j.number(FAN_ACTIVE_TIME_KEY, in.fan_h, kTbDecimals);
    if (in.temperature_control) {
      j.number(HEATER_CURRENT_KEY, in.heater_a, kTbDecimals);
      j.number(DESIRED_TEMPERATURE_KEY, in.desired_temperature_c, kTbDecimals);
      j.number(HEATER_ACTIVE_TIME_KEY, in.heater_h, kTbDecimals);
    }
    if (in.humidity_control) {
      j.integer(DESIRED_HUMIDITY_ROOM_KEY, in.desired_humidity_pct);
    }
    j.boolean(CONTROL_ACTIVE_KEY, true);
  } else {
    j.boolean(CONTROL_ACTIVE_KEY, false);
    j.number(STANBY_TIME_KEY, in.standby_h, kTbDecimals);
  }
  // The mode once per run of the temperature control.
  if (!in.temperature_control) {
    after.mode_posted = false;
  } else if (!state.mode_posted) {
    after.mode_posted = true;
    j.text(CONTROL_MODE_KEY, in.skin_mode ? "SKIN" : "AIR");
  }
  if (in.humidity_control) {
    j.number(HUMIDIFIER_CURRENT_KEY, in.v5_a, kTbDecimals);
    j.number(HUMIDIFIER_VOLTAGE_KEY, in.v5_v, kTbDecimals);
    j.number(HUMIDIFIER_ACTIVE_TIME_KEY, in.humidifier_h, kTbDecimals);
  }
  if (in.phototherapy) {
    j.number(PHOTOTHERAPY_CURRENT_KEY, in.lamp_a, kTbDecimals);
    j.number(PHOTHERAPY_ACTIVE_TIME_KEY, in.photo_h, kTbDecimals);
  }
  if (in.fan_commanded) {
    if (std::isfinite(in.fan_rpm) && in.fan_rpm >= 0.0f) {
      j.integer(FAN_RPM_KEY, static_cast<long>(in.fan_rpm + 0.5f));
    }
    j.integer(FAN_PWM_KEY, in.fan_pwm);
  }

  const size_t n = j.finish();
  if (next != nullptr) {
    *next = (n > 0) ? after : state;
  }
  return n;
}

size_t tbBuildConfig(const TbConfigInput &in, char *out, size_t len)
{
  JsonOut j(out, len);
  j.integer(SN_KEY, in.serial);
  j.integer(SYSTEM_RESET_REASON, in.reset_reason);
  j.integer(HW_NUM_KEY, in.hw_num);
  const char revision[2] = {in.hw_revision, '\0'};
  j.text(HW_REV_KEY, revision);
  j.text(FW_VERSION_KEY, in.fw_version);
  j.integer(FREE_HEAP_KEY, static_cast<long>(in.free_heap));
  j.integer(MIN_FREE_HEAP_KEY, static_cast<long>(in.min_free_heap));
  j.integer(UPTIME_S_KEY, static_cast<long>(in.uptime_s));
  if (in.hmi_boot_count >= 0) {
    j.integer(HMI_BOOT_COUNT_KEY, in.hmi_boot_count);
  }
  if (in.hmi_last_reset >= 0) {
    j.integer(HMI_LAST_RST_KEY, in.hmi_last_reset);
  }
  j.boolean(FAN_FEEDBACK_PRESENT_KEY, in.fan_has_feedback);
  j.integer(UI_LANGUAGE_KEY, in.language);
  j.boolean(CALIBRATED_SENSOR_KEY, in.calibrated);
  j.boolean(GPRS_CONNECTIVITY_KEY, false);
  j.boolean(WIFI_CONNECTIVITY_KEY, true);
  return j.finish();
}

void TbPublishSchedule::connected(void)
{
  up_          = true;
  config_sent_ = false;
  ever_tried_  = false;
}

void TbPublishSchedule::disconnected(void)
{
  up_ = false;
}

bool TbPublishSchedule::telemetryDue(uint32_t now_ms) const
{
  if (!up_) {
    return false;
  }
  if (!ever_tried_) {
    return true;
  }
  return static_cast<uint32_t>(now_ms - last_ms_) >= kPeriodMs;
}

void TbPublishSchedule::telemetryTried(uint32_t now_ms)
{
  ever_tried_ = true;
  last_ms_    = now_ms;
}
