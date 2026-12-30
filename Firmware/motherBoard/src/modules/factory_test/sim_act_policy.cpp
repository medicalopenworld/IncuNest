#include "modules/factory_test/sim_act_policy.h"

#include <string.h>

// Ver sim_act_policy.h para la historia y el porque.

SimActDecision sim_act_decide(const SimActInputs *in) {
  if (in->sim_failed) return SIM_ACT_SKIP_NO_SIM;
  if (in->iccid_known && !in->is_onomondo) return SIM_ACT_SKIP_OTHER_SIM;

  // Lo que contesta la API en esta pasada manda sobre lo que conste de antes.
  if (in->api == SIM_ACT_API_ACTIVE) return SIM_ACT_PASS_API;
  if (in->api == SIM_ACT_API_REJECTED) return SIM_ACT_FAIL_API;
  if (in->api == SIM_ACT_API_UNREACHABLE) {
    return in->known_active ? SIM_ACT_PASS_KNOWN : SIM_ACT_WARN_API;
  }
  if (in->api == SIM_ACT_API_RUNNING) {
    if (in->elapsed_ms < in->timeout_ms) return SIM_ACT_WAIT;
    return in->known_active ? SIM_ACT_PASS_KNOWN : SIM_ACT_WARN_NO_ANSWER;
  }

  const bool evidence_due = in->elapsed_ms >= SIM_ACT_EVIDENCE_TIMEOUT_MS;

  if (!in->api_available) {
    if (in->iccid_known && in->known_active) return SIM_ACT_PASS_KNOWN;
    if (!evidence_due) return SIM_ACT_WAIT;
    return in->iccid_known ? SIM_ACT_WARN_UNCONFIRMED : SIM_ACT_WARN_NO_ICCID;
  }

  if (!in->iccid_known) {
    return in->elapsed_ms >= in->timeout_ms ? SIM_ACT_WARN_NO_ICCID
                                            : SIM_ACT_WAIT;
  }
  if (in->wifi) return SIM_ACT_ASK_API;
  if (in->known_active && evidence_due) return SIM_ACT_PASS_KNOWN;
  return in->elapsed_ms >= in->timeout_ms ? SIM_ACT_WARN_NO_WIFI : SIM_ACT_WAIT;
}

bool sim_iccid_matches(const char *stored, const char *current) {
  if (stored == nullptr || current == nullptr) return false;
  if (stored[0] == '\0' || current[0] == '\0') return false;
  return strcmp(stored, current) == 0;
}

GsmNetDecision gsm_net_decide(bool sim_failed, bool wifi, bool attached,
                              uint32_t elapsed_ms, uint32_t timeout_ms) {
  if (sim_failed) return GSM_NET_SKIP_NO_SIM;
  if (wifi) return GSM_NET_SKIP_WIFI;
  if (attached) return GSM_NET_PASS;
  return elapsed_ms >= timeout_ms ? GSM_NET_WARN_NO_NET : GSM_NET_WAIT;
}
