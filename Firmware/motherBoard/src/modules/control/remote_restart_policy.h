#pragma once

// Reinicio remoto de la incubadora (motherBoard + display) desde ThingsBoard,
// separado del hardware para poder probarlo en host.
//
// El RPC `restart` (por 2G o por WiFi) llega a la motherBoard. Esta decide con
// remote_restart_check() si se puede; si no, contesta el motivo. Si si:
//   1. espera REMOTE_RESTART_RESPONSE_GRACE_MS para que la respuesta del RPC
//      salga hacia ThingsBoard (el SDK la publica DESPUES de volver del
//      callback: reiniciar dentro del callback la perdia, y el servidor daba
//      el RPC por caducado);
//   2. vuelve a comprobar (el estado puede haber cambiado en ese tiempo);
//   3. manda CTRL,RESTART al display y espera HMI,RESTART_ACK hasta
//      REMOTE_RESTART_HMI_ACK_TIMEOUT_MS. El display contesta y se reinicia;
//   4. sin ACK y con un rail que alimente al display (V19, PWR_5V_EN), corta
//      ese rail REMOTE_RESTART_HMI_POWER_OFF_MS y lo restaura
//      (remote_restart_after_hmi());
//   5. comprueba una ultima vez y se reinicia ella (ESP.restart()).
//
// Primero el display y despues la placa: al reves, la placa ya no estaria para
// darle la orden.
//
// Se NIEGA si hay tratamiento activo (control de temperatura, de humedad o
// fototerapia) o un test de fabrica en curso. Un reinicio por software es
// ESP_RST_SW, que es un arranque con restoreState (initHardware.cpp): se
// salta el autotest y se reanuda lo guardado en NVS. Con la guarda, lo
// guardado es "nada activo", y la placa ademas lo vuelve a escribir asi justo
// antes de reiniciarse.
//
// Test de regresion: motherBoard/test/test_remote_restart_policy.

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Margen para que la respuesta del RPC salga antes de tocar nada.
#define REMOTE_RESTART_RESPONSE_GRACE_MS 3000u
// Cuanto se espera el HMI,RESTART_ACK del display.
#define REMOTE_RESTART_HMI_ACK_TIMEOUT_MS 3000u
// Corte del rail del display cuando no contesta (solo V19).
#define REMOTE_RESTART_HMI_POWER_OFF_MS 2000u

typedef enum {
  REMOTE_RESTART_OK = 0,
  REMOTE_RESTART_REFUSED_TEMPERATURE_CONTROL,
  REMOTE_RESTART_REFUSED_HUMIDITY_CONTROL,
  REMOTE_RESTART_REFUSED_PHOTOTHERAPY,
  REMOTE_RESTART_REFUSED_FACTORY_TEST,
  REMOTE_RESTART_REFUSED_IN_PROGRESS,
  REMOTE_RESTART_REFUSED_INTERNAL,
} RemoteRestartVerdict;

typedef struct {
  uint8_t actuation;        // ActuationMode (control_types.h)
  bool temperature_control; // in3.temperatureControl
  bool humidity_control;    // in3.humidityControl
  bool phototherapy;        // in3.phototherapy
  bool factory_test_running;
  bool restart_in_progress; // ya hay un reinicio remoto en marcha
} RemoteRestartState;

// REMOTE_RESTART_OK o el primer motivo de rechazo. NULL -> REFUSED_INTERNAL.
RemoteRestartVerdict remote_restart_check(const RemoteRestartState *s);

// Motivo para la respuesta del RPC ("temperature_control_active", ...).
// Cadena vacia para REMOTE_RESTART_OK. Nunca NULL.
const char *remote_restart_reason(RemoteRestartVerdict v);

typedef enum {
  REMOTE_RESTART_STEP_RESTART_BOARD = 0, // reiniciar ya la motherBoard
  REMOTE_RESTART_STEP_CUT_HMI_POWER, // cortar y restaurar el rail, luego reiniciar
} RemoteRestartStep;

// Que hacer tras esperar al display. Sin ACK y sin rail que cortar (V18) solo
// queda reiniciar la placa: el display seguira como estaba.
RemoteRestartStep remote_restart_after_hmi(bool hmi_acked,
                                           bool can_cut_hmi_power);

#ifdef __cplusplus
} // extern "C"
#endif
