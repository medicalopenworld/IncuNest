/* Activation of the unit's Onomondo SIM. See sim_activator.h. */
#include "system/sim_activator.h"

#include <cstdio>
#include <cstring>

#include "esp_crt_bundle.h"
#include "esp_http_client.h"
#include "nvs.h"
#include "sdkconfig.h"

#include "settings_keys.h"
#include "sim_activation.h"

#if CONFIG_INCUNEST_DC_BENCH_NET && __has_include("Credentials.h")
#include "Credentials.h"
#endif

namespace {

constexpr char kKeyOnomondo[] = "onomondo_key"; // the current firmware's proposal

} // namespace

void simWipe(void *p, size_t len)
{
  volatile unsigned char *b = static_cast<volatile unsigned char *>(p);
  while (len-- > 0) {
    *b++ = 0;
  }
}

bool simKeyRead(char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return false;
  }
  out[0]       = '\0';
  bool found   = false;
  nvs_handle_t h;
  if (nvs_open(settings_keys::NS_CFG, NVS_READONLY, &h) == ESP_OK) {
    size_t n = len;
    found    = nvs_get_str(h, kKeyOnomondo, out, &n) == ESP_OK && out[0] != '\0';
    nvs_close(h);
  }
#if defined(DC_ONOMONDO_API_KEY)
  if (!found) {
    // BENCH ONLY: the key of the local Credentials.h, never in a unit's image.
    snprintf(out, len, "%s", DC_ONOMONDO_API_KEY);
    found = out[0] != '\0';
  }
#endif
  if (!found || !simKeyLooksValid(out)) {
    simWipe(out, len);
    return false;
  }
  return true;
}

void simApiRequest(const char *method, const char *iccid, const char *key, const char *body,
                   int *status, char *resp, size_t len)
{
  *status = 0;
  resp[0] = '\0';
  char url[64];
  snprintf(url, sizeof(url), "https://%s/sims/%s", kSimApiHost, iccid);
  esp_http_client_config_t cfg = {};
  cfg.url                      = url;
  cfg.method                   = strcmp(method, "PATCH") == 0 ? HTTP_METHOD_PATCH : HTTP_METHOD_GET;
  cfg.timeout_ms               = static_cast<int>(kSimHttpTimeoutMs);
  cfg.crt_bundle_attach        = esp_crt_bundle_attach;
  cfg.disable_auto_redirect    = true;
  cfg.buffer_size              = 1024;
  cfg.buffer_size_tx           = 1024;
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr) {
    return;
  }
  // The raw key, no "Bearer": with the prefix the API answers 401.
  esp_http_client_set_header(client, "authorization", key);
  esp_http_client_set_header(client, "accept", "application/json");
  const int body_len = body != nullptr ? static_cast<int>(strlen(body)) : 0;
  if (body_len > 0) {
    esp_http_client_set_header(client, "content-type", "application/json");
  }
  bool ok = esp_http_client_open(client, body_len) == ESP_OK;
  if (ok && body_len > 0) {
    ok = esp_http_client_write(client, body, body_len) == body_len;
  }
  if (ok) {
    ok = esp_http_client_fetch_headers(client) >= 0;
  }
  if (ok) {
    *status  = esp_http_client_get_status_code(client);
    size_t n = 0;
    while (n + 1 < len) {
      const int r = esp_http_client_read(client, resp + n, static_cast<int>(len - 1 - n));
      if (r <= 0) {
        break;
      }
      n += static_cast<size_t>(r);
    }
    resp[n] = '\0';
  }
  esp_http_client_close(client);
  esp_http_client_cleanup(client);
}
