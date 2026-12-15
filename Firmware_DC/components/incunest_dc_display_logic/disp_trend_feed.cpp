#include "disp_trend_feed.h"

#include "disp_trend_policy.h"

TrendSample dispTrendSample(bool tel_live, const DispTel &tel, bool state_live,
                            const DispState &state)
{
  TrendSample s = trend_empty_sample();
  if (tel_live) {
    s.v[TREND_AIR]  = trend_tenths(tel.air_c, tel.air_valid);
    s.v[TREND_SKIN] = trend_tenths(tel.skin_c, tel.skin_valid);
    s.v[TREND_HUM]  = trend_tenths(static_cast<float>(tel.hum_pct), tel.hum_valid);
  }
  if (state_live) {
    // controlMode of CTRL,STATE: 1 air, 0 skin.
    const TrendSetpointValidity ok = trend_setpoint_validity(state.actuation, state.controlMode == 1);
    s.v[TREND_SP_AIR]  = trend_tenths(static_cast<float>(state.airSetpoint), ok.air);
    s.v[TREND_SP_SKIN] = trend_tenths(static_cast<float>(state.skinSetpoint), ok.skin);
    s.v[TREND_SP_HUM]  = trend_tenths(static_cast<float>(state.humiditySetpoint), ok.hum);
  }
  return s;
}

int DispTrendFeed::alarmEdges(bool state_live, uint32_t alarm_mask, DispTrendEdge *out, int max)
{
  if (!state_live) {
    return 0;
  }
  const uint32_t changed = mask_ ^ alarm_mask;
  mask_                  = alarm_mask;
  int n                  = 0;
  for (int id = 0; id < 32 && changed != 0; id++) {
    const uint32_t bit = 1u << id;
    if ((changed & bit) == 0) {
      continue;
    }
    if (out != nullptr && n < max) {
      out[n].id     = static_cast<uint8_t>(id);
      out[n].raised = (alarm_mask & bit) != 0;
      n++;
    }
  }
  return n;
}

bool DispTrendFeed::babyChanged(bool state_live, uint32_t active_seq)
{
  if (!state_live) {
    return false;
  }
  if (!baby_known_) {
    baby_known_ = true;
    baby_       = active_seq;
    return false;
  }
  if (active_seq == baby_) {
    return false;
  }
  baby_ = active_seq;
  return true;
}
