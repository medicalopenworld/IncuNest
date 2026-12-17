// Inputs of the alarm checks for a unit where everything is well at `now_ms`:
// air sensor reading, no skin probe, control off, 12 V, display talking, fan
// off on a unit without tachometer (the tests of the fan say otherwise).
#pragma once

#include "alarm_detectors.h"

inline AlarmInputs alarmInputsAllWell(uint32_t now_ms)
{
  AlarmInputs in            = {};
  in.air_c                  = 25.0f;
  in.skin_c                 = 0.0f;
  in.humidity_pct           = 50.0f;
  in.air_ok_ms              = now_ms;
  in.skin_ok_ms             = 0;
  in.sensors_started_ms     = 1000;
  in.temperature_control    = false;
  in.humidity_control       = false;
  in.skin_mode              = false;
  in.desired_temperature_c  = 36.0f;
  in.desired_humidity_pct   = 60.0f;
  in.air_cutout_c           = 40.0f;
  in.skin_cutout_c          = 37.5f;
  in.supply_monitor_present = true;
  in.system_voltage         = 12.0f;
  in.hmi_ever_seen          = true;
  in.hmi_last_line_ms       = now_ms;
  in.fan_has_feedback       = false;
  in.fan_pid_enabled        = true;
  in.fan_commanded          = false;
  in.fan_energised          = false;
  in.fan_loop_closed        = false;
  in.fan_rpm                = 0.0f;
  in.fan_pid_output         = 0.0f;
  return in;
}
