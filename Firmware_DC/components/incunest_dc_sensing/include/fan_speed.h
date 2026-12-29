/*
 * Fan speed from the periods of the tachometer, as fanSpeedHandler() of the
 * current firmware (Firmware/motherBoard/src/modules/sensors/sensors_module.cpp)
 * computes it. The periods come from fan_tach_edge() (incunest_dc_logic),
 * full periods, rising edge to rising edge, already cleared of glitches.
 *
 *   - a period longer than the 1 s timeout is dropped: it pairs the first
 *     edge after the fan was stopped with the last one before;
 *   - every accepted period goes through the 6th-order Butterworth of the
 *     current firmware, fn = 0.02 (designed as 10 Hz at 1 kHz; it is called
 *     once per period, so its real cut-off follows the speed: finding PRB-39);
 *   - rpm = 2 * FAN_RPM_CONVERSION / filtered period;
 *   - no accepted period for 1 s: 0 rpm.
 *
 * One difference: the current firmware starts the filter from a zero state
 * and lets it settle in initHardware() before trusting it (a zero period is
 * an absurd speed). Here the filter starts on the first period after the fan
 * was stopped, so the first speed is already that of the period. During the
 * spin-up that follows, the sixth-order filter rings (its output swings far
 * from the real period, even below zero; measured on the PC, up to 8 times
 * the real speed). Two guards:
 *   - kFanReprimeSamples periods in a row more than kFanReprimeDeviation away
 *     from the filtered one start the filter again on the period: the speed
 *     follows a spin-up or a change of duty within a few periods (measured on
 *     the PC: never more than 1.01 times the real speed), while a single odd
 *     period is still smoothed as before;
 *   - a filtered period shorter than kFanMinPeriodUs is never used: the
 *     period itself is (the current firmware publishes 0 when the output is
 *     <= 0; here a turning fan never reads 0 or an absurd speed).
 */
#pragma once

#include <cstdint>

#include "butterworth.h"

constexpr double kFanRpmConversion   = 13333333.0; // FAN_RPM_CONVERSION, half period
constexpr uint32_t kFanTimeoutMs     = 1000;       // FAN_UPDATE_TIME_MIN
constexpr double kFanFilterFn        = 2.0 * 10.0 / 1000.0;
constexpr uint32_t kFanMaxPlausibleRpm = 10000;    // FAN_RPM_MAX_PLAUSIBLE
// Shortest full period of a real fan: anything faster is a glitch.
constexpr uint32_t kFanMinPeriodUs =
    static_cast<uint32_t>(2.0 * kFanRpmConversion / kFanMaxPlausibleRpm);
constexpr float kFanReprimeDeviation  = 0.3f; // of the period
constexpr uint8_t kFanReprimeSamples  = 3;

class FanSpeed {
public:
  FanSpeed() : filter_(kFanFilterFn) {}

  // One full period from the tachometer, at time now_ms.
  void period(uint32_t period_us, uint32_t now_ms);

  // Call regularly: applies the timeout.
  void tick(uint32_t now_ms);

  double rpm() const { return rpm_; }
  bool spinning() const { return spinning_; }
  uint32_t dropped() const { return dropped_; }

private:
  ButterworthLowPass<6> filter_;
  double rpm_         = 0.0;
  bool spinning_      = false;
  uint32_t last_ms_   = 0;
  uint32_t dropped_   = 0;
  uint8_t off_        = 0; // periods in a row far from the filtered one
};
