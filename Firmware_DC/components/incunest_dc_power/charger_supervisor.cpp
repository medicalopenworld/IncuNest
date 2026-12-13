#include "charger_supervisor.h"

#include "charger_config.h"

void ChargerSupervisor::reset()
{
  configured_       = false;
  reconfig_failing_ = false;
  in_float_         = false;
  prev_adapter_     = false;
  low_timing_       = false;
  low_since_ms_     = 0;
  charge_policy_init(&policy_);
  policy_applied_ = CHG_POLICY_NORMAL;
  backoff_init(&backoff_);
  log_limiter_init(&config_log_);
  log_limiter_init(&reconfig_log_);
  log_limiter_init(&policy_log_);
  log_limiter_init(&float_log_);
  attempts_ = 0;
  failures_ = 0;
}

// The configuration leaves the chip at the absorption voltage, with the
// normal charge current and the charge not inhibited.
void ChargerSupervisor::restartAbsorption()
{
  policy_applied_ = CHG_POLICY_NORMAL;
  in_float_       = false;
  low_timing_     = false;
}

uint16_t ChargerSupervisor::configure(ChargerPort &port, uint32_t now_ms)
{
  attempts_++;
  if (port.configure()) {
    configured_ = true;
    restartAbsorption();
    backoff_ok(&backoff_);
    log_limiter_reset(&config_log_);
    return kChargerConfigured;
  }
  failures_++;
  backoff_failed(&backoff_, now_ms);
  return log_limiter_allow(&config_log_, now_ms) ? kChargerConfigFailed : 0;
}

uint16_t ChargerSupervisor::begin(ChargerPort &port, uint32_t now_ms)
{
  reset();
  return configure(port, now_ms);
}

uint16_t ChargerSupervisor::poll(ChargerPort &port, uint32_t now_ms)
{
  if (configured_ || !backoff_due(&backoff_, now_ms)) {
    return 0;
  }
  return configure(port, now_ms);
}

uint16_t ChargerSupervisor::onReading(ChargerPort &port, bool valid, const ChargerMeasurements &m,
                                      uint32_t now_ms)
{
  uint16_t events    = 0;
  const bool adapter = valid && m.ac_present;

  // The adapter appears: everything is written again. A failure leaves
  // prev_adapter_ as it was, so the edge repeats at the next reading.
  if (adapter && !prev_adapter_) {
    attempts_++;
    if (port.configure()) {
      configured_       = true;
      reconfig_failing_ = false;
      restartAbsorption();
      backoff_ok(&backoff_);
      log_limiter_reset(&reconfig_log_);
      events |= kChargerMainsBack;
    } else {
      failures_++;
      reconfig_failing_ = true;
      in_float_         = false;
      low_timing_       = false;
      if (log_limiter_allow(&reconfig_log_, now_ms)) {
        events |= kChargerMainsBackFailed;
      }
    }
  }
  if (valid) {
    // Without the adapter there is nothing left to configure: the failure is
    // closed and the next edge tries again.
    if (!m.ac_present) {
      reconfig_failing_ = false;
    }
    if (!reconfig_failing_) {
      prev_adapter_ = m.ac_present;
    }
  }

  // The policy follows the battery voltage also without the adapter, to have
  // the right mode when it comes back; it is written only with it.
  const ChargePolicyMode want = charge_policy_update(&policy_, valid, valid ? m.vbat_mv : 0);
  if (adapter && want != policy_applied_) {
    bool ok = configured_;
    if (ok && want == CHG_POLICY_INHIBIT) {
      ok = port.setChargeInhibit(true);
    } else if (ok) {
      ok = port.setChargeInhibit(false) &&
           port.setChargeCurrent(want == CHG_POLICY_REDUCED
                                     ? static_cast<uint16_t>(CHG_POLICY_REDUCED_MA)
                                     : kChargerChargeMa);
    }
    if (ok) {
      policy_applied_ = want;
      log_limiter_reset(&policy_log_);
      events |= kChargerPolicyApplied;
    } else if (log_limiter_allow(&policy_log_, now_ms)) {
      events |= kChargerPolicyFailed;
    }
  }

  // Absorption to float.
  if (adapter && !in_float_) {
    if (m.ichg_ma < kChargerTermMa) {
      if (!low_timing_) {
        low_timing_   = true;
        low_since_ms_ = now_ms;
      } else if (static_cast<uint32_t>(now_ms - low_since_ms_) >= kChargerTermHoldMs) {
        if (configured_ && port.setChargeVoltage(kChargerFloatMv)) {
          in_float_   = true;
          low_timing_ = false;
          log_limiter_reset(&float_log_);
          events |= kChargerFloatEntered;
        } else if (log_limiter_allow(&float_log_, now_ms)) {
          events |= kChargerFloatFailed;
        }
      }
    } else {
      low_timing_ = false;
    }
  }
  return events;
}

ChargerSupervisorStatus ChargerSupervisor::status() const
{
  ChargerSupervisorStatus s = {};
  s.configured       = configured_;
  s.reconfig_failing = reconfig_failing_;
  s.in_float         = in_float_;
  s.adapter_seen     = prev_adapter_;
  s.policy_wanted    = policy_.mode;
  s.policy_applied   = policy_applied_;
  s.config_attempts  = attempts_;
  s.config_failures  = failures_;
  s.retry_wait_ms    = backoff_.delay_ms;
  return s;
}
