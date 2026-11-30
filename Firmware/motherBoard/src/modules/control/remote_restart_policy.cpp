#include "modules/control/remote_restart_policy.h"

#include <stddef.h>

#include "control_types.h"

// Ver remote_restart_policy.h para la secuencia y el porque.

RemoteRestartVerdict remote_restart_check(const RemoteRestartState *s) {
  if (s == NULL) {
    return REMOTE_RESTART_REFUSED_INTERNAL;
  }
  if (s->restart_in_progress) {
    return REMOTE_RESTART_REFUSED_IN_PROGRESS;
  }
  if (s->factory_test_running) {
    return REMOTE_RESTART_REFUSED_FACTORY_TEST;
  }
  // Se mira el modo pedido (actuation) Y el lazo vivo: cualquiera de los dos
  // basta. Son lo mismo en regimen, pero si alguna vez divergen la duda va del
  // lado de no reiniciar.
  if (s->temperature_control || s->actuation == ACTUATION_TEMPERATURE ||
      s->actuation == ACTUATION_TEMP_AND_HUMIDITY) {
    return REMOTE_RESTART_REFUSED_TEMPERATURE_CONTROL;
  }
  if (s->humidity_control || s->actuation == ACTUATION_HUMIDITY) {
    return REMOTE_RESTART_REFUSED_HUMIDITY_CONTROL;
  }
  if (s->actuation != ACTUATION_OFF) {
    // Un modo desconocido: no se sabe que esta haciendo, asi que no se toca.
    return REMOTE_RESTART_REFUSED_TEMPERATURE_CONTROL;
  }
  if (s->phototherapy) {
    return REMOTE_RESTART_REFUSED_PHOTOTHERAPY;
  }
  return REMOTE_RESTART_OK;
}

const char *remote_restart_reason(RemoteRestartVerdict v) {
  switch (v) {
  case REMOTE_RESTART_OK:
    return "";
  case REMOTE_RESTART_REFUSED_TEMPERATURE_CONTROL:
    return "temperature_control_active";
  case REMOTE_RESTART_REFUSED_HUMIDITY_CONTROL:
    return "humidity_control_active";
  case REMOTE_RESTART_REFUSED_PHOTOTHERAPY:
    return "phototherapy_active";
  case REMOTE_RESTART_REFUSED_FACTORY_TEST:
    return "factory_test_running";
  case REMOTE_RESTART_REFUSED_IN_PROGRESS:
    return "restart_in_progress";
  case REMOTE_RESTART_REFUSED_INTERNAL:
  default:
    return "internal_error";
  }
}

RemoteRestartStep remote_restart_after_hmi(bool hmi_acked,
                                           bool can_cut_hmi_power) {
  if (!hmi_acked && can_cut_hmi_power) {
    return REMOTE_RESTART_STEP_CUT_HMI_POWER;
  }
  return REMOTE_RESTART_STEP_RESTART_BOARD;
}
