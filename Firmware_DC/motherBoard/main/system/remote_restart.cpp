#include "system/remote_restart.h"

#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"

#include "control_types.h"
#include "settings_keys.h"

#include "modules/actuators/actuators_module.h"
#include "protocol/CommTask.h"
#include "system/power_rails.h"

namespace {

constexpr const char *TAG       = "RRESTART";
constexpr uint32_t kTaskStack   = 4096;
constexpr UBaseType_t kTaskPrio = 6;
constexpr uint32_t kPollMs      = 50;

// A restart is under way. Only the request that grants it (under the lock)
// and the task when it gives up write it.
bool s_in_progress = false;
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

RemoteRestartState snapshot(bool in_progress)
{
  const HmiLinkStatus h   = CommunicationHost_Status();
  const ActuatorsStatus a = actuatorsStatus();
  RemoteRestartState st   = {};
  st.actuation            = static_cast<uint8_t>(h.actuation);
  st.temperature_control  = h.temperature_control;
  st.humidity_control     = h.humidity_control;
  st.phototherapy         = h.phototherapy_requested;
  // DC has no factory test yet (E1.5); an output driven by a bench order is
  // the same case: something may be energised outside the control.
  st.factory_test_running = a.enable || a.humidifier_written;
  st.restart_in_progress  = in_progress;
  return st;
}

RemoteRestartVerdict checkNow()
{
  const RemoteRestartState st = snapshot(false);
  return remote_restart_check(&st);
}

void giveUp(const char *stage, RemoteRestartVerdict v)
{
  ESP_LOGW(TAG, "remote restart given up (%s): %s", stage, remote_restart_reason(v));
  portENTER_CRITICAL(&s_mux);
  s_in_progress = false;
  portEXIT_CRITICAL(&s_mux);
}

void restartTask(void *)
{
  // 1. Let the RPC answer go out.
  vTaskDelay(pdMS_TO_TICKS(REMOTE_RESTART_RESPONSE_GRACE_MS));
  // 2. The state may have changed meanwhile.
  RemoteRestartVerdict v = checkNow();
  if (v != REMOTE_RESTART_OK) {
    giveUp("before the display", v);
    vTaskDelete(nullptr);
    return;
  }
  // 3. The display first.
  CommunicationHost_RequestHmiRestart();
  bool acked        = false;
  const TickType_t t0 = xTaskGetTickCount();
  while ((xTaskGetTickCount() - t0) < pdMS_TO_TICKS(REMOTE_RESTART_HMI_ACK_TIMEOUT_MS)) {
    if (CommunicationHost_HmiRestartAcked()) {
      acked = true;
      break;
    }
    vTaskDelay(pdMS_TO_TICKS(kPollMs));
  }
  ESP_LOGW(TAG, "display %s", acked ? "confirmed the restart" : "did not answer");
  // 4. A silent display: its rail is cut (V19). The check above already made
  //    sure the humidifier, on the same rail, is stopped.
  if (remote_restart_after_hmi(acked, true) == REMOTE_RESTART_STEP_CUT_HMI_POWER) {
    ESP_LOGW(TAG, "display rail off for %u ms", static_cast<unsigned>(REMOTE_RESTART_HMI_POWER_OFF_MS));
    pwr5vSet(false);
    vTaskDelay(pdMS_TO_TICKS(REMOTE_RESTART_HMI_POWER_OFF_MS));
    pwr5vSet(true);
  }
  // 5. Last check, then the board.
  v = checkNow();
  if (v != REMOTE_RESTART_OK) {
    // The display is already restarting; back, it asks the board, which is
    // still running. Better than restarting with a therapy just started.
    giveUp("before the board", v);
    vTaskDelete(nullptr);
    return;
  }
  // The next start is a software reset, which resumes what NVS says: nothing.
  nvs_handle_t h;
  if (nvs_open(settings_keys::NS_STATE, NVS_READWRITE, &h) == ESP_OK) {
    nvs_set_u8(h, settings_keys::KEY_ACTUATION, 0);
    nvs_set_u8(h, settings_keys::KEY_PHOTO_ACTIVE, 0);
    nvs_commit(h);
    nvs_close(h);
  }
  ESP_LOGW(TAG, "restarting the motherBoard");
  vTaskDelay(pdMS_TO_TICKS(100));
  esp_restart();
}

} // namespace

RemoteRestartVerdict remoteRestartRequest(const char *transport)
{
  portENTER_CRITICAL(&s_mux);
  const bool busy = s_in_progress;
  portEXIT_CRITICAL(&s_mux);
  const RemoteRestartState st = snapshot(busy);
  RemoteRestartVerdict v      = remote_restart_check(&st);
  if (v == REMOTE_RESTART_OK) {
    portENTER_CRITICAL(&s_mux);
    if (s_in_progress) {
      v = REMOTE_RESTART_REFUSED_IN_PROGRESS;
    } else {
      s_in_progress = true;
    }
    portEXIT_CRITICAL(&s_mux);
  }
  if (v != REMOTE_RESTART_OK) {
    ESP_LOGW(TAG, "remote restart by %s refused: %s", transport, remote_restart_reason(v));
    return v;
  }
  if (xTaskCreatePinnedToCore(restartTask, "rrestart", kTaskStack, nullptr, kTaskPrio, nullptr, 0) !=
      pdPASS) {
    giveUp("no task", REMOTE_RESTART_REFUSED_INTERNAL);
    return REMOTE_RESTART_REFUSED_INTERNAL;
  }
  ESP_LOGW(TAG, "remote restart by %s accepted", transport);
  return REMOTE_RESTART_OK;
}
