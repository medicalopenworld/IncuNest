#include "modules/comm/tb_credentials.h"

#include <Preferences.h>

#include "config/preferences_keys.h"
#include "esp_log.h"

static const char *TAG = "TB_ID";

static TbIdentity s_identity = {};

// Seccion critica y no un mutex: GPRSMonitorTask borra la tarea GPRS si se
// cuelga, y un mutex tomado en ese momento dejaria a la WiFi esperando para
// siempre. Dentro solo hay copias cortas: ni NVS, ni heap, ni log.
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

static TbCommitResult commit(const char *token) {
  portENTER_CRITICAL(&s_mux);
  const TbCommitResult result = tb_identity_commit(&s_identity, token);
  portEXIT_CRITICAL(&s_mux);
  return result;
}

bool tb_credentials_load(String &token) {
  Preferences p;
  p.begin(NS_GPRS, true);
  const bool provisioned = p.getUChar(KEY_PROVISIONED, 0) != 0;
  if (provisioned) {
    token = p.getString(KEY_TOKEN, "");
  }
  p.end();
  if (provisioned) {
    commit(token.c_str());
  }
  return provisioned;
}

bool tb_credentials_adopt(String &token) {
  char copy[TB_IDENTITY_TOKEN_MAX + 1] = "";
  portENTER_CRITICAL(&s_mux);
  const char *const known = tb_identity_token(&s_identity);
  if (known) {
    strlcpy(copy, known, sizeof(copy));
  }
  portEXIT_CRITICAL(&s_mux);
  if (copy[0] == '\0') return false;
  token = copy;
  return true;
}

bool tb_credentials_store(const char *granted, String &token) {
  switch (commit(granted)) {
  case TB_COMMIT_NEW: {
    // Solo llega aqui un transporte por arranque: la NVS no se escribe dos
    // veces ni desde dos tareas.
    Preferences p;
    p.begin(NS_GPRS, false);
    p.putString(KEY_TOKEN, granted);
    p.putUChar(KEY_PROVISIONED, 1);
    p.end();
    break;
  }
  case TB_COMMIT_KEPT:
    ESP_LOGW(TAG, "la placa ya tenia token: se conserva y el recien concedido "
                  "queda sin usar en el servidor");
    break;
  case TB_COMMIT_INVALID:
    ESP_LOGE(TAG, "token vacio o demasiado largo: no se guarda");
    return false;
  }
  return tb_credentials_adopt(token);
}

bool tb_credentials_claim(TbLink link) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&s_mux);
  const bool ok = tb_identity_claim(&s_identity, link, now);
  portEXIT_CRITICAL(&s_mux);
  return ok;
}

void tb_credentials_release(TbLink link) {
  portENTER_CRITICAL(&s_mux);
  tb_identity_release(&s_identity, link);
  portEXIT_CRITICAL(&s_mux);
}

bool tb_credentials_in_flight(TbLink link) {
  const uint32_t now = millis();
  portENTER_CRITICAL(&s_mux);
  const bool in_flight = tb_identity_in_flight(&s_identity, link, now);
  portEXIT_CRITICAL(&s_mux);
  return in_flight;
}
