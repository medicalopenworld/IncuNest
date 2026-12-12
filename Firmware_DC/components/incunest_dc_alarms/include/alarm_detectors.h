/*
 * Alarm conditions of the motherBoard that need no actuator (step A5 of
 * E1.2): thermal cut-outs, sensor faults, deviation from the set point,
 * supply undervoltage and link with the display.
 *
 * Port of the checks of security.cpp of the current firmware, with the same
 * thresholds and times, as pure logic: the caller gives the measurements and
 * the time, and the detectors declare each condition to alarm_machine.
 *
 * Conditions that are NOT declared here, because what detects them belongs to
 * a later step: fan failure and blocked air outlet (B1), heater fault and
 * heater sensor fault (B2), phototherapy lamp (B4), mains interruption and
 * low battery (B5), SensorBoard and noise (not in E1.2).
 */
#pragma once

#include <cstdint>

// What the checks look at. The temperatures and the humidity are "as the
// alarm checks of the current firmware see them": a sensor whose last reading
// failed reads 0, it does not keep its last value.
struct AlarmInputs {
  float air_c;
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
// A sensor with no good reading for this long has failed.
inline constexpr uint32_t kAirSensorStaleMs         = 5000;
inline constexpr uint32_t kSkinSensorStaleMs        = 5000;
// Stabilisation window after the therapy starts.
inline constexpr uint32_t kAlarmStabilizationMin    = 30;
// Undervoltage: system rail between these, looked at every kSupplyCheckPeriodMs.
inline constexpr float kSupplyUndervoltageMinV      = 0.0f;
inline constexpr float kSupplyUndervoltageMaxV      = 8.0f;
inline constexpr uint32_t kSupplyCheckPeriodMs      = 2000;
// Link with the display: silence that is too long, and how long a display
// that has never spoken is waited for after start-up.
inline constexpr uint32_t kHmiLinkTimeoutMs         = 5000;
inline constexpr uint32_t kHmiLinkBootGraceMs       = 15000;

class AlarmDetectors {
 public:
  // Start of a session: nothing present, the stabilisation window counting
  // from time 0 as after a cold start of the current firmware.
  void reset();

  // The therapy starts: the low side of the temperature deviation and the
  // humidity deviation are not evaluated, and the high side is not announced,
  // until `remaining_min` have gone by. The current firmware gives the whole
  // window (30 min) when actuation is switched on and 0 when it resumes a
  // therapy after a restart.
  void startStabilization(uint32_t now_ms, uint32_t remaining_min = kAlarmStabilizationMin);
  uint32_t stabilizationRemainingMs(uint32_t now_ms) const;

  // One pass of every check, in the order of securityCheck().
  void update(const AlarmInputs &in, uint32_t now_ms);

 private:
  void checkThermalCutouts(const AlarmInputs &in, uint32_t now_ms);
  void checkDeviations(const AlarmInputs &in, uint32_t now_ms);
  void checkSensors(const AlarmInputs &in, uint32_t now_ms);
  void checkSupply(const AlarmInputs &in, uint32_t now_ms);
  void checkHmiLink(const AlarmInputs &in, uint32_t now_ms);
  struct StaleWatch {
    uint32_t last_ok_ms     = 0;
    uint32_t first_check_ms = 0;
    bool looked             = false;
    bool stale              = false;
  };
  bool stale(StaleWatch *w, uint32_t ok_ms, uint32_t started_ms, uint32_t limit_ms,
             uint32_t now_ms) const;

  uint32_t window_start_ms_   = 0;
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
  uint32_t last_supply_check_ms_ = 0;
};
