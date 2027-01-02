#include "modules/control/air_pair_check.h"

static void reset_runs(AirPairCheck *c) {
  c->bad_run = false;
  c->good_run = false;
}

void air_pair_check_sample(AirPairCheck *c, uint8_t used, float spread,
                           uint32_t now_ms) {
  if (c == 0 || used == 0) return;

  // Tras un hueco sin muestras se empieza de cero.
  if (c->have && (uint32_t)(now_ms - c->last_ms) > AIR_PAIR_STALE_MS) {
    c->raised = false;
    reset_runs(c);
  }
  c->have = true;
  c->last_ms = now_ms;

  const bool bad = used == 1 || (used == 2 && spread > AIR_PAIR_TRIP_DIFF_C);
  const bool good = used >= 3 || (used == 2 && spread < AIR_PAIR_CLEAR_DIFF_C);

  if (bad) {
    c->good_run = false;
    if (!c->bad_run) {
      c->bad_run = true;
      c->bad_since = now_ms;
    }
    if ((uint32_t)(now_ms - c->bad_since) >= AIR_PAIR_ON_HOLD_MS) {
      c->raised = true;
    }
  } else if (good) {
    c->bad_run = false;
    if (!c->good_run) {
      c->good_run = true;
      c->good_since = now_ms;
    }
    if ((uint32_t)(now_ms - c->good_since) >= AIR_PAIR_OFF_HOLD_MS) {
      c->raised = false;
    }
  } else {
    reset_runs(c);
  }
}

bool air_pair_check_condition(const AirPairCheck *c, uint32_t now_ms) {
  if (c == 0 || !c->have || !c->raised) return false;
  return (uint32_t)(now_ms - c->last_ms) <= AIR_PAIR_STALE_MS;
}
