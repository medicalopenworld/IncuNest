/*
 * Supervisor of the BQ25730 charger (block B5 of E1.2): when the charger is
 * configured, when that is tried again, and what is written to it while it
 * charges. Port of the charger part of sensors_Task() of the current firmware
 * (Firmware/motherBoard/src/main.cpp), as pure logic: the writes go through a
 * ChargerPort, which on the board is the driver and on a PC a test double.
 *
 * What it does:
 *
 *   1. Configuration. One attempt at start-up. If the chip does not answer or
 *      a write fails, it is tried again after 5 s, and after each failure the
 *      wait doubles up to 5 min (retry_backoff.h).
 *   2. Mains back. When a reading shows the adapter and the reading before did
 *      not, the whole configuration is written again: the chip may have lost
 *      its input limits, and the battery may have discharged, so it goes back
 *      to absorption. If that fails it is tried again at every reading.
 *   3. Charge policy by battery voltage (charge_policy.h): inhibited above
 *      15.0 V, 512 mA below 10.5 V, 1.92 A otherwise. Written only with the
 *      adapter present and when the mode wanted is not the one applied.
 *   4. Absorption to float. With the charge current below 320 mA for 60 s in
 *      a row, the charge voltage goes down to 13.648 V.
 *
 * Differences with the current firmware, on purpose:
 *
 *   - Float is entered only if the write of the float voltage succeeded; if
 *     not, it is tried again at the next reading. The current firmware marks
 *     float without looking at the result, and a write that fails leaves the
 *     battery at the absorption voltage while the unit shows it as full.
 *   - Every successful configuration, not only the one of the mains coming
 *     back, restarts absorption: the configuration writes the absorption
 *     voltage, so "float" would no longer be true.
 *   - The messages of a failure that repeats are limited to one every 5 min,
 *     also those of the policy (the current firmware writes one a second).
 *
 * Not thread safe: one task calls it (the sensors task).
 */
#pragma once

#include <cstdint>

#include "charger_adc.h"
#include "modules/control/charge_policy.h"
#include "modules/util/retry_backoff.h"

// The writes to the charger. Every method returns false if it could not be
// done (no answer, or a value read back that is not the one written).
class ChargerPort {
 public:
  virtual ~ChargerPort() = default;
  // The whole configuration (charger_config.h), absorption voltage included.
  virtual bool configure() = 0;
  virtual bool setChargeInhibit(bool inhibit) = 0;
  virtual bool setChargeCurrent(uint16_t ma) = 0;
  virtual bool setChargeVoltage(uint16_t mv) = 0;
};

// What happened in a call, for the caller to write in the log. Bits.
enum ChargerEvent : uint16_t {
  kChargerConfigured          = 1u << 0, // configuration written (start-up or a retry)
  kChargerConfigFailed        = 1u << 1, // not written; tried again later (said once every 5 min)
  kChargerMainsBack           = 1u << 2, // the adapter appeared and the configuration was written again
  kChargerMainsBackFailed     = 1u << 3, // it appeared and the configuration failed (limited)
  kChargerPolicyApplied       = 1u << 4,
  kChargerPolicyFailed        = 1u << 5, // (limited)
  kChargerFloatEntered        = 1u << 6,
  kChargerFloatFailed         = 1u << 7, // (limited)
};

struct ChargerSupervisorStatus {
  bool configured;        // the whole configuration has been written at least once
  bool reconfig_failing;  // the configuration at the return of the mains is failing
  bool in_float;          // the float voltage is the one written
  bool adapter_seen;      // the last valid reading showed the adapter
  ChargePolicyMode policy_wanted;
  ChargePolicyMode policy_applied;
  uint32_t config_attempts;
  uint32_t config_failures;
  uint32_t retry_wait_ms; // wait after the last failed attempt, 0 if none
};

class ChargerSupervisor {
 public:
  ChargerSupervisor() { reset(); }
  void reset();

  // Start-up: the first attempt. Returns ChargerEvent bits.
  uint16_t begin(ChargerPort &port, uint32_t now_ms);

  // Every pass of the task: the retries of a configuration that has not been
  // written yet. Returns ChargerEvent bits.
  uint16_t poll(ChargerPort &port, uint32_t now_ms);

  // After every complete reading of the charger (once a second). `valid` is
  // false when the chip did not answer; `m` is then ignored. Returns
  // ChargerEvent bits.
  uint16_t onReading(ChargerPort &port, bool valid, const ChargerMeasurements &m, uint32_t now_ms);

  bool configured() const { return configured_; }
  bool reconfigFailing() const { return reconfig_failing_; }
  // What the battery gauge takes as "full".
  bool inFloat() const { return in_float_; }
  ChargerSupervisorStatus status() const;

 private:
  uint16_t configure(ChargerPort &port, uint32_t now_ms);
  void restartAbsorption();

  bool configured_;
  bool reconfig_failing_;
  bool in_float_;
  bool prev_adapter_;
  bool low_timing_;      // the charge current is below the end-of-absorption threshold
  uint32_t low_since_ms_;
  ChargePolicy policy_;
  ChargePolicyMode policy_applied_;
  Backoff backoff_;
  LogLimiter config_log_;
  LogLimiter reconfig_log_;
  LogLimiter policy_log_;
  LogLimiter float_log_;
  uint32_t attempts_;
  uint32_t failures_;
};
