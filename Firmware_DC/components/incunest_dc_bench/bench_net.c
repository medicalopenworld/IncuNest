/* Bench network: WiFi station with the credentials stored in the NVS. */
#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "bench_internal.h"

#define RECONNECT_DELAY_US (5 * 1000 * 1000)
/* A freshly updated image that has no IP address after this time is taken as
 * bad: the bootloader goes back to the previous one. */
#define VERIFY_TIMEOUT_MS (120 * 1000)
#define GOT_IP_BIT BIT0

#define BENCH_TRY(call)                                              \
  do {                                                               \
    esp_err_t err_ = (call);                                         \
    if (err_ != ESP_OK) {                                            \
      ESP_LOGE(TAG, "%s: %s", #call, esp_err_to_name(err_));         \
      return;                                                        \
    }                                                                \
  } while (0)

static const char *TAG = "BENCH";

static incunest_dc_bench_config_t s_config;
static EventGroupHandle_t s_events;
static esp_timer_handle_t s_reconnect_timer;

static void reconnect(void *arg)
{
  (void)arg;
  esp_wifi_connect();
}

static void on_wifi_event(void *arg, esp_event_base_t base, int32_t id, void *data)
{
  (void)arg;
  (void)base;
  if (id == WIFI_EVENT_STA_START) {
    esp_wifi_connect();
  } else if (id == WIFI_EVENT_STA_DISCONNECTED) {
    const wifi_event_sta_disconnected_t *event = data;
    ESP_LOGW(TAG, "wifi down (reason %d), next attempt in 5 s", (int)event->reason);
    /* A plain delay: reconnecting at once floods the event loop when the
     * access point keeps refusing the station. */
    esp_timer_stop(s_reconnect_timer);
    esp_timer_start_once(s_reconnect_timer, RECONNECT_DELAY_US);
  }
}

static void on_got_ip(void *arg, esp_event_base_t base, int32_t id, void *data)
{
  (void)arg;
  (void)base;
  (void)id;
  const ip_event_got_ip_t *event = data;
  ESP_LOGI(TAG, "wifi up, address " IPSTR, IP2STR(&event->ip_info.ip));
  xEventGroupSetBits(s_events, GOT_IP_BIT);
}

/* Runs only on the first start of an image written by POST /update. */
static void verify_task(void *arg)
{
  (void)arg;
  EventBits_t bits =
      xEventGroupWaitBits(s_events, GOT_IP_BIT, pdFALSE, pdFALSE, pdMS_TO_TICKS(VERIFY_TIMEOUT_MS));
  if (bits & GOT_IP_BIT) {
    ESP_LOGI(TAG, "new image accepted: it reached the network");
    esp_ota_mark_app_valid_cancel_rollback();
  } else {
    ESP_LOGE(TAG, "new image rejected: no network in %d s, back to the previous one",
             VERIFY_TIMEOUT_MS / 1000);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
  vTaskDelete(NULL);
}

static bool running_image_pending(void)
{
  esp_ota_img_states_t state;
  return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
         state == ESP_OTA_IMG_PENDING_VERIFY;
}

static bool read_credentials(const char *nvs_namespace, wifi_config_t *wifi)
{
  nvs_handle_t nvs;
  if (nvs_open(nvs_namespace, NVS_READONLY, &nvs) != ESP_OK) {
    return false;
  }
  char ssid[sizeof(wifi->sta.ssid) + 1] = "";
  char password[sizeof(wifi->sta.password) + 1] = "";
  size_t len = sizeof(ssid);
  bool found = nvs_get_str(nvs, "ssid", ssid, &len) == ESP_OK && ssid[0] != '\0';
  len = sizeof(password);
  if (nvs_get_str(nvs, "password", password, &len) != ESP_OK) {
    password[0] = '\0'; /* open network */
  }
  nvs_close(nvs);
  if (found) {
    memcpy(wifi->sta.ssid, ssid, strnlen(ssid, sizeof(wifi->sta.ssid)));
    memcpy(wifi->sta.password, password, strnlen(password, sizeof(wifi->sta.password)));
  }
  return found;
}

void incunest_dc_bench_start(const incunest_dc_bench_config_t *config)
{
  s_config = *config;

  /* The product owns the WiFi (the motherBoard's network task): only the
   * HTTP server here, on the network it brings up. The product also decides
   * whether a new image is good. */
  if (s_config.wifi_nvs_namespace == NULL) {
    ESP_LOGI(TAG, "bench HTTP server on the product's network");
    if (!bench_http_start(&s_config)) {
      ESP_LOGE(TAG, "HTTP server not started");
    }
    return;
  }

  s_events = xEventGroupCreate();
  if (s_events == NULL) {
    return;
  }

  /* Before anything that may fail, so that a bad image is always rejected. */
  if (running_image_pending()) {
    ESP_LOGW(TAG, "first start of a new image: it must reach the network in %d s",
             VERIFY_TIMEOUT_MS / 1000);
    xTaskCreate(verify_task, "bench_verify", 4096, NULL, 5, NULL);
  }

  /* The NVS holds the settings of the board: never erased from here. */
  BENCH_TRY(nvs_flash_init());

  wifi_config_t wifi = {0};
  if (!read_credentials(s_config.wifi_nvs_namespace, &wifi)) {
    ESP_LOGW(TAG, "no WiFi network stored in NVS namespace '%s': bench network off",
             s_config.wifi_nvs_namespace);
    return;
  }

  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char hostname[32];
  snprintf(hostname, sizeof(hostname), "%s-%02x%02x", s_config.hostname_prefix, mac[4], mac[5]);

  BENCH_TRY(esp_netif_init());
  BENCH_TRY(esp_event_loop_create_default());
  esp_netif_t *netif = esp_netif_create_default_wifi_sta();
  if (netif == NULL) {
    ESP_LOGE(TAG, "no WiFi network interface");
    return;
  }
  BENCH_TRY(esp_netif_set_hostname(netif, hostname));

  const esp_timer_create_args_t timer_args = {.callback = reconnect, .name = "bench_wifi"};
  BENCH_TRY(esp_timer_create(&timer_args, &s_reconnect_timer));

  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  BENCH_TRY(esp_wifi_init(&init));
  /* The credentials stay where the firmware keeps them: no second copy. */
  BENCH_TRY(esp_wifi_set_storage(WIFI_STORAGE_RAM));
  BENCH_TRY(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, on_wifi_event, NULL));
  BENCH_TRY(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, on_got_ip, NULL));
  BENCH_TRY(esp_wifi_set_mode(WIFI_MODE_STA));
  BENCH_TRY(esp_wifi_set_config(WIFI_IF_STA, &wifi));
  BENCH_TRY(esp_wifi_start());
  /* Mobile hotspots tend to drop stations that sleep. */
  BENCH_TRY(esp_wifi_set_ps(WIFI_PS_NONE));

  ESP_LOGI(TAG, "joining '%s' as %s (%02X:%02X:%02X:%02X:%02X:%02X)", (const char *)wifi.sta.ssid,
           hostname, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);

  if (!bench_http_start(&s_config)) {
    ESP_LOGE(TAG, "HTTP server not started");
  }
}
