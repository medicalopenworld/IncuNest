#include "system/remote_restart.h"

#include <Arduino.h>
#include <Preferences.h>

#include "CommTask.h"
#include "config/preferences_keys.h"
#include "main.h"
#include "modules/factory_test/factory_test_api.h"
#include "system/power_rails.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Ver modules/control/remote_restart_policy.h para la secuencia completa.

extern IncuNest_parameters in3;

static const char *TAG_RR = "RRESTART";

#define REMOTE_RESTART_TASK_STACK_BYTES 4096
// Por debajo de Communication_Task (7), que drena la cola hacia el display y
// recibe su ACK, y por encima de la tarea GPRS (5): la espera no depende de
// que el modem este ocupado.
#define REMOTE_RESTART_TASK_PRIORITY 6
#define REMOTE_RESTART_POLL_MS 50

// Hay un reinicio en marcha. Solo lo escriben el callback que lo concede
// (bajo la guarda) y la tarea si aborta. Dos RPC a la vez por WiFi y 2G son
// dos tareas distintas: el portMUX evita que ambos lo concedan.
static volatile bool s_inProgress = false;
static portMUX_TYPE s_rrMux = portMUX_INITIALIZER_UNLOCKED;

static RemoteRestartState snapshotState(bool inProgress) {
  RemoteRestartState st;
  st.actuation = (uint8_t)in3.actuation;
  st.temperature_control = in3.temperatureControl;
  st.humidity_control = in3.humidityControl;
  st.phototherapy = in3.phototherapy;
  st.factory_test_running = factoryTestRunning();
  st.restart_in_progress = inProgress;
  return st;
}

static RemoteRestartVerdict checkNow(void) {
  const RemoteRestartState st = snapshotState(false);
  return remote_restart_check(&st);
}

static void abortRestart(const char *stage, RemoteRestartVerdict v) {
  ESP_LOGW(TAG_RR, "[RRESTART] abortado (%s): %s", stage,
           remote_restart_reason(v));
  portENTER_CRITICAL(&s_rrMux);
  s_inProgress = false;
  portEXIT_CRITICAL(&s_rrMux);
}

static void remoteRestartTask(void *) {
  // 1. Que salga la respuesta del RPC.
  vTaskDelay(pdMS_TO_TICKS(REMOTE_RESTART_RESPONSE_GRACE_MS));

  // 2. El estado puede haber cambiado mientras tanto.
  RemoteRestartVerdict v = checkNow();
  if (v != REMOTE_RESTART_OK) {
    abortRestart("antes del display", v);
    vTaskDelete(NULL);
    return;
  }

  // 3. Primero el display.
  CommunicationHost_HmiRestartAckClear();
  if (!CommunicationHost_EnqueueWait("CTRL,RESTART\n", 500)) {
    ESP_LOGW(TAG_RR, "[RRESTART] CTRL,RESTART no entro en la cola");
  }
  bool acked = false;
  const uint32_t t0 = millis();
  while ((uint32_t)(millis() - t0) < REMOTE_RESTART_HMI_ACK_TIMEOUT_MS) {
    if (CommunicationHost_HmiRestartAcked()) {
      acked = true;
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(REMOTE_RESTART_POLL_MS));
  }
  ESP_LOGW(TAG_RR, "[RRESTART] display %s",
           acked ? "confirmo el reinicio" : "sin respuesta");

  // 4. Display mudo: en la V19 se le corta la alimentacion. La guarda ya
  //    asegura que el humidificador, que cuelga del mismo rail, esta parado.
  if (remote_restart_after_hmi(acked, HW_NUM >= 19) ==
      REMOTE_RESTART_STEP_CUT_HMI_POWER) {
    ESP_LOGW(TAG_RR, "[RRESTART] fallback: PWR_5V_EN off %u ms",
             (unsigned)REMOTE_RESTART_HMI_POWER_OFF_MS);
    pwr5vSet(false);
    vTaskDelay(pdMS_TO_TICKS(REMOTE_RESTART_HMI_POWER_OFF_MS));
    pwr5vSet(true);
  }

  // 5. Ultima comprobacion y la placa.
  v = checkNow();
  if (v != REMOTE_RESTART_OK) {
    // El display ya se esta reiniciando; al volver pide el estado a la placa,
    // que sigue en marcha. Mejor eso que reiniciar con un tratamiento recien
    // arrancado.
    abortRestart("antes de la placa", v);
    vTaskDelete(NULL);
    return;
  }
  // Arranque siguiente = ESP_RST_SW = restoreState. La guarda acaba de
  // confirmar que no hay nada activo en RAM; se deja igual en NVS para que el
  // arranque no reanude nada aunque una escritura anterior se hubiera perdido.
  {
    Preferences p;
    p.begin(NS_STATE, false);
    p.putUChar(KEY_ACTUATION, 0);
    p.putUChar(KEY_PHOTO_ACTIVE, 0);
    p.end();
  }
  ESP_LOGW(TAG_RR, "[RRESTART] reiniciando la motherBoard");
  vTaskDelay(pdMS_TO_TICKS(100));
  ESP.restart();
}

RemoteRestartVerdict remoteRestartRequest(const char *transport) {
  RemoteRestartVerdict v;
  portENTER_CRITICAL(&s_rrMux);
  const RemoteRestartState st = snapshotState(s_inProgress);
  v = remote_restart_check(&st);
  if (v == REMOTE_RESTART_OK) {
    s_inProgress = true;
  }
  portEXIT_CRITICAL(&s_rrMux);

  if (v != REMOTE_RESTART_OK) {
    ESP_LOGW(TAG_RR, "[RRESTART] RPC por %s rechazado: %s",
             transport ? transport : "?", remote_restart_reason(v));
    return v;
  }
  if (xTaskCreatePinnedToCore(
          remoteRestartTask, "RRESTART", REMOTE_RESTART_TASK_STACK_BYTES, NULL,
          REMOTE_RESTART_TASK_PRIORITY, NULL, CORE_ID_FREERTOS) != pdPASS) {
    portENTER_CRITICAL(&s_rrMux);
    s_inProgress = false;
    portEXIT_CRITICAL(&s_rrMux);
    ESP_LOGE(TAG_RR, "[RRESTART] no se pudo crear la tarea");
    return REMOTE_RESTART_REFUSED_INTERNAL;
  }
  ESP_LOGW(TAG_RR, "[RRESTART] RPC por %s aceptado: display y placa en %u ms",
           transport ? transport : "?",
           (unsigned)REMOTE_RESTART_RESPONSE_GRACE_MS);
  return REMOTE_RESTART_OK;
}
