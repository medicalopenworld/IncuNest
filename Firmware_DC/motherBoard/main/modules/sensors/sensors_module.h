/*
 * Periodic reading of the sensors that feed the display: skin probe and air
 * sensor. One task owns those sensors; everybody else reads its last result.
 *
 * Skin probe (step A4 of E1.2): the chain of the current firmware, fault
 * classification, filter, calibration and fine tuning (skin_chain.h).
 */
#pragma once

#include <cstdint>

#include "charger_adc.h"
#include "charger_supervisor.h"
#include "skin_chain.h"
#include "system/stored_settings.h"

struct SensorsSnapshot {
  // When the periodic readings started (esp_log_timestamp), 0 if not yet.
  uint32_t started_ms;

  // Skin probe. *_c holds the last valid value; *_ok_ms is the time
  // (esp_log_timestamp) it was taken, 0 if there has been none.
  float skin_c;          // the temperature of the device
  float skin_filtered_c; // before calibration and fine tuning
  uint32_t skin_ok_ms;
  bool skin_valid;       // the last conversion gave a temperature
  // Last conversion of the skin probe input, valid or not.
  bool skin_read_ok; // the ADC answered
  uint32_t skin_reads; // conversions asked of the ADC since start-up
  uint32_t skin_fails; // those the ADC did not answer
  bool skin_saturated;
  float skin_mv;
  SkinProbeReading skin_reading; // fault class of the last conversion
  bool skin_calibrated;          // a two-point calibration is applied

  // Air sensor on J14.
  float air_c;
  uint32_t air_ok_ms;
  bool air_valid; // the last reading gave a temperature
  uint32_t air_reads; // readings asked of the air sensor since start-up
  uint32_t air_fails; // those that gave no temperature
  float humidity_pct;
  uint32_t humidity_ok_ms;
  float air_redundant_c;
  uint32_t air_redundant_ok_ms;

  // Supply of the fan (INA3221), in every cycle (5 a second): the start-up
  // test of the fan follows its current. `fan_samples` counts the readings.
  // The speed is read by the control task, which owns the fan
  // (modules/actuators).
  float fan_v;
  float fan_a;
  uint32_t fan_ok_ms;
  uint32_t fan_samples;

  // External ambient sensor (SHT4x, primary bus), once a second. Telemetry
  // only: not the air of the cabin.
  float ambient_c;
  float ambient_rh_pct;
  uint32_t ambient_ok_ms;

  // System rail (INA3221), in every cycle: its voltage feeds the undervoltage
  // alarm and its current is the reference of the current ramp of the heater
  // (`system_samples` counts the readings). system_monitor_present: it
  // answered when the readings started.
  bool system_monitor_present;
  float system_v;
  float system_a;
  uint32_t system_ok_ms;
  uint32_t system_samples;

  // Heater (second INA3221), in every cycle: the start-up test of the heater
  // follows its current. `heater_samples` counts the readings.
  // heater_monitor_present: it answered when the readings started.
  // heater_monitor_lost: it was present and then failed
  // kHeaterMonitorFailsToLost readings in a row. Taken back with the first
  // good reading: how long it must answer before its alarm goes is for the
  // alarm checks to say (alarm_detectors.h, finding PRB-41).
  // heater_monitor_fails: readings failed since start-up, with it present.
  bool heater_monitor_present;
  bool heater_monitor_lost;
  uint32_t heater_monitor_fails;
  float heater_v;
  float heater_a;
  uint32_t heater_ok_ms;
  uint32_t heater_samples;

  // Phototherapy lamp (main INA3221, channel 2), in every cycle: its intensity
  // loop and its fault alarm follow this current. `lamp_samples` counts the
  // readings: the loop only moves on one it has not used yet.
  float lamp_v;
  float lamp_a;
  uint32_t lamp_ok_ms;
  uint32_t lamp_samples;

  // Charger (BQ25730), once a second; charger_ok_ms as above.
  ChargerMeasurements charger;
  uint32_t charger_ok_ms;
  // What the supervisor of the charger has done (charger_supervisor.h, block
  // B5): configuration, charge policy and float.
  ChargerSupervisorStatus charger_sup;
  // Registers that read back different from what the last configuration
  // wrote (bit i: register i of charger_config.h). 0 if none.
  uint16_t charger_config_diff;
  // The charger gives no valid reading of the mains for 30 s, or its
  // configuration at the return of the mains is failing. The alarms tell it
  // as ALARM_CHARGER_FAULT, of low priority (finding PRB-07); the current
  // firmware has no alarm for it (known issue 25 there).
  bool charger_comm_fault;
  // Battery gauge of the current firmware, fed by the charger readings. Its
  // percentage is stored every 5 points (battery_persist.h) and restored at
  // start-up.
  uint8_t battery_state; // BattGaugeState
  uint8_t battery_level; // 0..4 bars
  uint8_t battery_pct;
  bool battery_known;
  bool battery_low;      // discharging and at 10 % or less (battery_gauge_report_low)
  uint32_t battery_report; // battery_gauge_pack(): what CTRL,BATT carries

  // Mains (block B5), in every cycle (5 a second): the AC_STAT bit of the
  // charger and its CHRG_OK pin, combined as the current firmware does
  // (mains_reading_combine: present only if every source that answers says
  // so). `mains_samples` counts the readings: the detector of the mains alarm
  // takes one sample per reading.
  bool mains_valid;       // some source answered
  bool mains_present;
  bool mains_reg_valid;   // the charger answered its status register
  bool mains_reg_present; // AC_STAT
  bool mains_pin_usable;  // false for 1.5 s after a write to the charger
  bool mains_pin;         // CHRG_OK
  uint32_t mains_samples;
  uint32_t mains_valid_ms; // time of the last valid reading, 0 if none

  // Least stack the sensors task has had free, in bytes.
  uint32_t stack_free;
};

// HEATER_SENSOR_DROPOUT_ALARM_CYCLES of the current firmware. There a reading
// is tried every 110 ms; here every 200 ms, so the 10 readings take 2 s.
inline constexpr uint32_t kHeaterMonitorFailsToLost = 10;

// Looks for the air sensor and starts the task. Call once, after the 5 V rail
// is up and boardSensorsInit() has run. The calibration of the skin probe is
// taken from `settings` now (it changes only with a new calibration).
void sensorsStart(const DeviceSettings &settings);

SensorsSnapshot sensorsSnapshot(void);

// true if a value taken at ok_ms is recent enough to be shown.
bool sensorReadingFresh(uint32_t ok_ms);
