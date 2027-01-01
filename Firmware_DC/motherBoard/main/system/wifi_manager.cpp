#include "system/wifi_manager.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/time.h>

#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_ota_ops.h"
#include "esp_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "modules/actuators/actuators_module.h"
#include "modules/util/wifi_dwell.h"
#include "nvs.h"
#include "system/modem_manager.h"
#include "system/tb_client.h"
#include "tz_by_ip.h"
#include "wifi_policy.h"

namespace {

const char *const TAG = "NET";

// The namespace and keys of the current firmware (preferences_keys.h).
constexpr const char *kNs        = "mb_wifi";
constexpr const char *kKeySsid   = "ssid";
constexpr const char *kKeyPass   = "password";
constexpr const char *kKeyDwSsid = "dw_ssid";
constexpr const char *kKeyDwFrst = "dw_first";
constexpr const char *kKeyDwDay  = "dw_day";
constexpr const char *kKeyDwDays = "dw_days";

// A freshly updated image that has no IP address after this time is taken as
// bad: the bootloader goes back to the previous one. (Step 5 of E1.3 makes
// that "has reached ThingsBoard".)
constexpr uint32_t kVerifyTimeoutMs = 120 * 1000;
constexpr EventBits_t kGotIpBit     = BIT0;
constexpr uint32_t kRssiPeriodMs    = 2000;
constexpr uint32_t kDwellPeriodMs   = 60 * 1000;
constexpr uint32_t kNetStack        = 8192;
TaskHandle_t s_net_task             = nullptr;

// The time zone from the public IP address, over HTTPS (E1.3, step 2). The
// service is provisional: its terms for a product are to be checked (README
// of incunest_dc_net). It answers in the format of the World Time API.
constexpr const char *kTzUrl      = "https://time.now/developer/api/ip";
constexpr int kTzTimeoutMs        = 10000;
constexpr size_t kTzBodyMax       = 1024;

enum class MsgKind : uint8_t { Credentials, Disconnected, GotIp, LostIp };

struct Msg {
  MsgKind kind;
  int reason;
  uint32_t ip;
  WifiCredentials creds; // only with Credentials; wiped once taken
};

QueueHandle_t s_queue       = nullptr;
EventGroupHandle_t s_events = nullptr;
portMUX_TYPE s_mux          = portMUX_INITIALIZER_UNLOCKED;
WifiManagerStatus s_status  = {};

// The time SNTP brought: written in the lwIP task, taken by the
// communication task.
portMUX_TYPE s_ntp_mux  = portMUX_INITIALIZER_UNLOCKED;
bool s_ntp_new          = false;
int64_t s_ntp_wall_us   = 0;
int64_t s_ntp_mono_us   = 0;

// The offset the service gave: written by the network task, taken by the
// communication task (tz_source is not safe between tasks).
bool s_tz_new      = false;
int s_tz_quarters  = 0;

// Owned by the network task.
TzPoll s_tz_poll;
WifiCredSelector s_select;
WifiRetry s_retry;
WifiDwell s_dwell     = {};
bool s_dwell_loaded   = false;
bool s_sntp_started   = false;
bool s_told_no_creds  = false;
uint32_t s_pause_from_ms       = 0; // bench: no WiFi for s_pause_ms from here
uint32_t s_pause_ms            = 0;
volatile uint32_t s_pause_ask_s = 0; // written by the HTTP task
bool s_leaving        = false; // we left the network on purpose, to join another
char s_joined_ssid[kWifiSsidMax + 1] = "";

uint32_t nowMs()
{
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

template <typename F> void withStatus(F f)
{
  portENTER_CRITICAL(&s_mux);
  f(s_status);
  portEXIT_CRITICAL(&s_mux);
}

bool post(const Msg &m)
{
  return s_queue != nullptr && xQueueSend(s_queue, &m, 0) == pdTRUE;
}

void onWifiEvent(void *, esp_event_base_t, int32_t id, void *data)
{
  if (id == WIFI_EVENT_STA_DISCONNECTED) {
    Msg m    = {};
    m.kind   = MsgKind::Disconnected;
    m.reason = static_cast<const wifi_event_sta_disconnected_t *>(data)->reason;
    post(m);
  }
}

void onIpEvent(void *, esp_event_base_t, int32_t id, void *data)
{
  Msg m = {};
  if (id == IP_EVENT_STA_GOT_IP) {
    m.kind = MsgKind::GotIp;
    m.ip   = static_cast<const ip_event_got_ip_t *>(data)->ip_info.ip.addr;
    xEventGroupSetBits(s_events, kGotIpBit);
  } else if (id == IP_EVENT_STA_LOST_IP) {
    m.kind = MsgKind::LostIp;
  } else {
    return;
  }
  post(m);
}

// --- NVS ---------------------------------------------------------------------

bool readStored(WifiCredentials *c)
{
  wifiCredentialsWipe(c);
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) != ESP_OK) {
    return false;
  }
  size_t len = sizeof(c->ssid);
  const bool found = nvs_get_str(h, kKeySsid, c->ssid, &len) == ESP_OK && c->ssid[0] != '\0';
  len = sizeof(c->password);
  if (nvs_get_str(h, kKeyPass, c->password, &len) != ESP_OK) {
    c->password[0] = '\0'; // open network
  }
  nvs_close(h);
  if (!found) {
    wifiCredentialsWipe(c);
  }
  return found;
}

bool writeStored(const WifiCredentials &c)
{
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) {
    return false;
  }
  const bool ok = nvs_set_str(h, kKeySsid, c.ssid) == ESP_OK &&
                  nvs_set_str(h, kKeyPass, c.password) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}

void loadDwell()
{
  wifi_dwell_clear(&s_dwell);
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READONLY, &h) == ESP_OK) {
    size_t len = sizeof(s_dwell.ssid);
    if (nvs_get_str(h, kKeyDwSsid, s_dwell.ssid, &len) != ESP_OK) {
      s_dwell.ssid[0] = '\0';
    }
    nvs_get_u32(h, kKeyDwFrst, &s_dwell.firstEpoch);
    nvs_get_u32(h, kKeyDwDay, &s_dwell.lastDayIndex);
    nvs_get_u16(h, kKeyDwDays, &s_dwell.days);
    nvs_close(h);
  }
  s_dwell_loaded = true;
}

void saveDwell()
{
  nvs_handle_t h;
  if (nvs_open(kNs, NVS_READWRITE, &h) != ESP_OK) {
    ESP_LOGW(TAG, "days on this network not saved: NVS not open");
    return;
  }
  const bool ok = nvs_set_str(h, kKeyDwSsid, s_dwell.ssid) == ESP_OK &&
                  nvs_set_u32(h, kKeyDwFrst, s_dwell.firstEpoch) == ESP_OK &&
                  nvs_set_u32(h, kKeyDwDay, s_dwell.lastDayIndex) == ESP_OK &&
                  nvs_set_u16(h, kKeyDwDays, s_dwell.days) == ESP_OK && nvs_commit(h) == ESP_OK;
  nvs_close(h);
  if (!ok) {
    ESP_LOGW(TAG, "days on this network not saved");
  }
}

void dwellPoll()
{
  if (s_joined_ssid[0] == '\0') {
    return;
  }
  if (!s_dwell_loaded) {
    loadDwell();
  }
  const uint32_t now_epoch = static_cast<uint32_t>(time(nullptr));
  if (wifi_dwell_update(&s_dwell, s_joined_ssid, now_epoch)) {
    saveDwell();
  }
  const uint16_t days = s_dwell.days;
  withStatus([&](WifiManagerStatus &s) { s.dwell_days = days; });
}

// --- The driver ----------------------------------------------------------------

void attempt()
{
  const WifiCredentials *c = s_select.next();
  const bool pending       = s_select.lastWasPending();
  withStatus([&](WifiManagerStatus &s) { s.trying_pending = pending; });
  if (c == nullptr) {
    if (!s_told_no_creds) {
      s_told_no_creds = true;
      ESP_LOGW(TAG, "no WiFi network stored and none from the display: WiFi idle");
    }
    return;
  }
  s_told_no_creds = false;
  // Leaving a network on purpose is not a drop (the disconnection event of
  // esp_wifi_disconnect() comes after the new attempt has started). Joined
  // means associated, with or without an address: associated and waiting for
  // DHCP, the echo is reason 8 (ASSOC_LEAVE), and counted as a failure its
  // quick retry would cut the new attempt short (review of E1.3).
  wifi_ap_record_t ap_now;
  s_leaving = wifiManagerStatus().up || esp_wifi_sta_get_ap_info(&ap_now) == ESP_OK;
  wifi_config_t cfg = {};
  memcpy(cfg.sta.ssid, c->ssid, strnlen(c->ssid, sizeof(cfg.sta.ssid)));
  memcpy(cfg.sta.password, c->password, strnlen(c->password, sizeof(cfg.sta.password)));
  esp_wifi_disconnect();
  esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
  memset(&cfg, 0, sizeof(cfg));
  if (err == ESP_OK) {
    err = esp_wifi_connect();
  }
  withStatus([](WifiManagerStatus &s) { s.attempts++; });
  // The SSID is not a secret; the password is never logged.
  if (err == ESP_OK) {
    ESP_LOGI(TAG, "joining '%s' (%s credentials)", c->ssid, pending ? "display's" : "stored");
  } else {
    ESP_LOGW(TAG, "joining '%s' (%s credentials): %s", c->ssid, pending ? "display's" : "stored",
             esp_err_to_name(err));
  }
}

void startSntp()
{
  if (s_sntp_started) {
    return;
  }
  // The servers of the current firmware. sntp_sync_time() below keeps SNTP
  // from setting the clock by itself.
  esp_sntp_config_t cfg =
      ESP_NETIF_SNTP_DEFAULT_CONFIG_MULTIPLE(2, ESP_SNTP_SERVER_LIST("pool.ntp.org", "time.nist.gov"));
  const esp_err_t err = esp_netif_sntp_init(&cfg);
  s_sntp_started      = (err == ESP_OK);
  ESP_LOGI(TAG, "SNTP %s", s_sntp_started ? "started" : esp_err_to_name(err));
}

// One HTTPS request for the offset. Blocks the network task for a few
// seconds at most; the body (it carries the public IP) is never logged.
bool askTimeZone()
{
  const size_t internal_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  heap_caps_monitor_local_minimum_free_size_start();
  esp_http_client_config_t cfg = {};
  cfg.url                      = kTzUrl;
  cfg.timeout_ms               = kTzTimeoutMs;
  cfg.crt_bundle_attach        = esp_crt_bundle_attach; // the server certificate is checked
  cfg.buffer_size              = 1024;
  cfg.keep_alive_enable        = false;
  esp_http_client_handle_t client = esp_http_client_init(&cfg);
  if (client == nullptr) {
    ESP_LOGW(TAG, "time zone: no HTTP client (memory)");
    heap_caps_monitor_local_minimum_free_size_stop();
    return false;
  }
  bool ok        = false;
  int status     = 0;
  int quarters   = 0;
  esp_err_t err  = esp_http_client_open(client, 0);
  if (err == ESP_OK) {
    esp_http_client_fetch_headers(client);
    status = esp_http_client_get_status_code(client);
    static char body[kTzBodyMax + 1];
    int len = 0;
    while (len < static_cast<int>(kTzBodyMax)) {
      const int n = esp_http_client_read(client, body + len, kTzBodyMax - len);
      if (n <= 0) {
        break;
      }
      len += n;
    }
    body[len] = '\0';
    // Only a whole answer: a read that ends on an error or a timeout leaves
    // a body cut short, which is not parsed.
    ok = status == 200 && esp_http_client_is_complete_data_received(client) &&
         tzParseWorldTimeOffset(body, &quarters);
    memset(body, 0, sizeof(body));
  }
  esp_http_client_cleanup(client);
  const size_t internal_min = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  heap_caps_monitor_local_minimum_free_size_stop();
  const int tls_cost = static_cast<int>(internal_before) - static_cast<int>(internal_min);
  withStatus([&](WifiManagerStatus &s) {
    s.tz_requests++;
    s.tz_ok += ok ? 1 : 0;
    s.tls_internal_peak = tls_cost > s.tls_internal_peak ? tls_cost : s.tls_internal_peak;
  });
  if (ok) {
    portENTER_CRITICAL(&s_ntp_mux);
    s_tz_quarters = quarters;
    s_tz_new      = true;
    portEXIT_CRITICAL(&s_ntp_mux);
    ESP_LOGI(TAG, "time zone by IP: %d quarters of an hour (internal RAM used by TLS: %d bytes)",
             quarters, tls_cost);
  } else {
    ESP_LOGW(TAG, "time zone by IP failed: %s, HTTP %d (internal RAM used by TLS: %d bytes)",
             esp_err_to_name(err), status, tls_cost);
  }
  return ok;
}

void handle(Msg &m)
{
  switch (m.kind) {
    case MsgKind::Credentials:
      s_select.setPending(m.creds);
      wifiCredentialsWipe(&m.creds);
      s_retry.newNetwork(nowMs()); // a new network: leave the current one
      attempt();
      break;
    case MsgKind::GotIp: {
      s_retry.linkUp();
      const bool was_pending = s_select.lastWasPending();
      // The SSID really joined, from the access point, for wifi_dwell and to
      // store the display's credentials: the configuration of the driver may
      // already be that of a new attempt when a late event of the network
      // being left is handled.
      wifi_ap_record_t ap = {};
      if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        snprintf(s_joined_ssid, sizeof(s_joined_ssid), "%.*s", static_cast<int>(sizeof(ap.ssid)),
                 reinterpret_cast<const char *>(ap.ssid));
      } else {
        s_joined_ssid[0] = '\0';
      }
      if (s_select.joined(s_joined_ssid[0] != '\0' ? s_joined_ssid : nullptr)) {
        // The credentials that joined are the selector's stored ones now.
        const bool ok = writeStored(s_select.stored());
        ESP_LOGI(TAG, "network from the display joined: %s in %s", ok ? "stored" : "NOT stored", kNs);
      }
      withStatus([&](WifiManagerStatus &s) {
        s.up             = true;
        s.ip             = m.ip;
        s.joins++;
        s.has_stored     = s_select.hasStored();
        s.trying_pending = false;
      });
      ESP_LOGI(TAG, "wifi up on '%s', address " IPSTR "%s", s_joined_ssid, IP2STR(reinterpret_cast<esp_ip4_addr_t *>(&m.ip)),
               was_pending ? " (display's network)" : "");
      startSntp();
      dwellPoll();
      break;
    }
    case MsgKind::LostIp:
    case MsgKind::Disconnected: {
      if (m.kind == MsgKind::Disconnected && s_leaving && m.reason == WIFI_REASON_ASSOC_LEAVE) {
        s_leaving = false;
        withStatus([](WifiManagerStatus &s) {
          s.up   = false;
          s.ip   = 0;
          s.rssi = 0;
          s.bars = -1;
        });
        ESP_LOGI(TAG, "left the network to join another");
        break;
      }
      if (m.kind == MsgKind::Disconnected && m.reason == WIFI_REASON_STA_LEAVING &&
          !wifiManagerStatus().up) {
        // The echo of the esp_wifi_disconnect() that opens every attempt,
        // while not joined: it arrives after the attempt has started and is
        // not its failure (that one comes later, e.g. 201 NO_AP_FOUND).
        // Counted as one, it would spend the quick retries at once.
        break;
      }
      if (m.kind == MsgKind::LostIp && !wifiManagerStatus().up) {
        // The IP lost event of esp_netif comes up to 120 s after the link
        // went down: the drop was handled then, and it is no attempt that
        // failed (its quick retry could cut an attempt in flight short).
        break;
      }
      s_leaving   = false;
      bool was_up = false;
      withStatus([&](WifiManagerStatus &s) {
        was_up = s.up;
        s.up   = false;
        s.ip   = 0;
        s.rssi = 0;
        s.bars = -1;
        if (m.kind == MsgKind::Disconnected) {
          s.last_reason = m.reason;
        }
        if (was_up) {
          s.drops++;
        }
      });
      if (was_up) {
        // The last attempt is that of the join: the next one goes at once.
        ESP_LOGW(TAG, "wifi down (%s %d), trying again",
                 m.kind == MsgKind::LostIp ? "IP lost" : "reason", m.reason);
        s_retry.linkDown();
      } else {
        // An attempt that failed: the first two are retried sooner.
        s_retry.failed(nowMs());
        const int n = s_retry.failures();
        ESP_LOGI(TAG, "not joined (%s %d), attempt %d failed, next in %" PRIu32 " s",
                 m.kind == MsgKind::LostIp ? "IP lost" : "reason", m.reason, n,
                 (n <= WifiRetry::kQuickRetries ? WifiRetry::kQuickMs[n - 1] : WifiRetry::kPeriodMs) / 1000);
      }
      xEventGroupClearBits(s_events, kGotIpBit);
      break;
    }
  }
}

void netTask(void *)
{
  uint32_t last_rssi  = 0;
  uint32_t last_dwell = 0;
  for (;;) {
    Msg m;
    if (xQueueReceive(s_queue, &m, pdMS_TO_TICKS(500)) == pdTRUE) {
      handle(m);
      wifiCredentialsWipe(&m.creds);
    }
    const uint32_t now = nowMs();
    if (s_pause_ask_s != 0) {
      s_pause_from_ms = now;
      s_pause_ms      = s_pause_ask_s * 1000u;
      s_pause_ask_s   = 0;
      ESP_LOGW(TAG, "bench: WiFi off for %" PRIu32 " s", s_pause_ms / 1000);
      esp_wifi_disconnect();
    }
    if (s_pause_ms != 0 && static_cast<uint32_t>(now - s_pause_from_ms) >= s_pause_ms) {
      s_pause_ms = 0;
    }
    if (s_pause_ms == 0 && s_retry.due(now)) {
      attempt();
    }
    if (s_retry.up() && static_cast<uint32_t>(now - last_rssi) >= kRssiPeriodMs) {
      last_rssi          = now;
      wifi_ap_record_t ap = {};
      if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        const int rssi = ap.rssi;
        withStatus([&](WifiManagerStatus &s) {
          s.rssi = rssi;
          s.bars = s.up ? wifiBarsFromRssi(rssi) : -1;
        });
      }
    }
    // SNTP goes out by whichever network there is: over the 2G too. (The time
    // zone by IP does not: the address of a SIM is that of its operator, which
    // may be in another country.)
    if (!s_sntp_started && modemManagerStatus().ppp_up) {
      startSntp();
    }
    if (s_tz_poll.due(s_retry.up(), now)) {
      s_tz_poll.result(askTimeZone());
    }
    if (s_retry.up() && static_cast<uint32_t>(now - last_dwell) >= kDwellPeriodMs) {
      last_dwell = now;
      dwellPoll();
    }
    // "WiFi and server" once the ThingsBoard client is connected, as the
    // current firmware (WIFIIsConnectedToServer()).
    const TbClientStatus tb = tbClientStatus();
    const bool server_up    = tb.state == TbClientState::Connected && tb.path == TbPath::Wifi;
    withStatus([&](WifiManagerStatus &s) { s.comm_status = wifiCommStatus(s.up, server_up); });
  }
}

// Runs only on the first start of an image written by POST /update.
// Whether an output may be energised: the same test as the forced restarts
// of the bench (the actuators enabled or the humidifier on).
bool outputsMayBeEnergised()
{
  const ActuatorsStatus act = actuatorsStatus();
  return act.enable || act.humidifier_written;
}

// The new image is kept once it reaches the network (the way back for the
// next update). Without network in kVerifyTimeoutMs it is rejected, but
// never while a therapy may be running: the restart back to the previous
// image would stop it in the middle (an update written while a therapy runs
// restarts into a resumed therapy, and the network may simply be away). The
// decision waits until the outputs are off, and the network may still come.
void verifyTask(void *)
{
  EventBits_t bits =
      xEventGroupWaitBits(s_events, kGotIpBit, pdFALSE, pdFALSE, pdMS_TO_TICKS(kVerifyTimeoutMs));
  bool told = false;
  while (!(bits & kGotIpBit) && outputsMayBeEnergised()) {
    if (!told) {
      told = true;
      ESP_LOGW(TAG, "new image: no network in %" PRIu32 " s and an output may be energised: "
                    "no restart until the outputs are off",
               kVerifyTimeoutMs / 1000);
    }
    bits = xEventGroupWaitBits(s_events, kGotIpBit, pdFALSE, pdFALSE, pdMS_TO_TICKS(1000));
  }
  if (bits & kGotIpBit) {
    ESP_LOGI(TAG, "new image accepted: it reached the network");
    esp_ota_mark_app_valid_cancel_rollback();
  } else {
    ESP_LOGE(TAG, "new image rejected: no network in %" PRIu32 " s, back to the previous one",
             kVerifyTimeoutMs / 1000);
    esp_ota_mark_app_invalid_rollback_and_reboot();
  }
  vTaskDelete(nullptr);
}

bool runningImagePending()
{
  esp_ota_img_states_t state;
  return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
         state == ESP_OTA_IMG_PENDING_VERIFY;
}

#define NET_TRY(call)                                                   \
  do {                                                                  \
    const esp_err_t err_ = (call);                                      \
    if (err_ != ESP_OK) {                                               \
      ESP_LOGE(TAG, "%s: %s: WiFi off", #call, esp_err_to_name(err_));  \
      return;                                                           \
    }                                                                   \
  } while (0)

} // namespace

// SNTP of lwIP calls this (a weak function there) with the time it got. Here
// the clock is NOT set: the time goes to the communication task, which sets
// it through time_source like any other source (README of incunest_dc_net).
extern "C" void sntp_sync_time(struct timeval *tv)
{
  portENTER_CRITICAL(&s_ntp_mux);
  s_ntp_wall_us = static_cast<int64_t>(tv->tv_sec) * 1000000 + tv->tv_usec;
  s_ntp_mono_us = esp_timer_get_time();
  s_ntp_new     = true;
  portEXIT_CRITICAL(&s_ntp_mux);
  sntp_set_sync_status(SNTP_SYNC_STATUS_COMPLETED);
}

bool wifiManagerTakeNtpTime(uint32_t *epoch_utc)
{
  portENTER_CRITICAL(&s_ntp_mux);
  const bool fresh    = s_ntp_new;
  const int64_t wall  = s_ntp_wall_us;
  const int64_t mono  = s_ntp_mono_us;
  s_ntp_new           = false;
  portEXIT_CRITICAL(&s_ntp_mux);
  if (!fresh) {
    return false;
  }
  withStatus([](WifiManagerStatus &s) { s.ntp_synced = true; });
  *epoch_utc = static_cast<uint32_t>((wall + (esp_timer_get_time() - mono)) / 1000000);
  return true;
}

bool wifiManagerTakeTimeZone(int *quarters)
{
  portENTER_CRITICAL(&s_ntp_mux);
  const bool fresh = s_tz_new;
  const int q      = s_tz_quarters;
  s_tz_new         = false;
  portEXIT_CRITICAL(&s_ntp_mux);
  if (fresh) {
    *quarters = q;
  }
  return fresh;
}

bool wifiManagerSetCredentials(const char *ssid, const char *password)
{
  // Checked again here, whoever calls: snprintf below would cut a longer
  // string to fit, and the board would try credentials nobody sent.
  if (wifiCredentialsCheck(ssid, password) != WifiCredCheck::Ok) {
    return false;
  }
  Msg m  = {};
  m.kind = MsgKind::Credentials;
  snprintf(m.creds.ssid, sizeof(m.creds.ssid), "%s", ssid);
  snprintf(m.creds.password, sizeof(m.creds.password), "%s", password);
  const bool ok = post(m);
  wifiCredentialsWipe(&m.creds);
  return ok;
}

bool wifiManagerBenchPause(uint32_t seconds)
{
  if (s_net_task == nullptr || seconds == 0 || seconds > kWifiBenchPauseMaxS) {
    return false;
  }
  s_pause_ask_s = seconds;
  return true;
}

WifiManagerStatus wifiManagerStatus(void)
{
  WifiManagerStatus copy;
  portENTER_CRITICAL(&s_mux);
  copy = s_status;
  portEXIT_CRITICAL(&s_mux);
  copy.stack_free = s_net_task != nullptr ? static_cast<int>(uxTaskGetStackHighWaterMark(s_net_task)) : -1;
  return copy;
}

void wifiManagerStart(int32_t serial_number)
{
  s_status.bars = -1;
  s_events      = xEventGroupCreate();
  s_queue       = xQueueCreate(6, sizeof(Msg));
  if (s_events == nullptr || s_queue == nullptr) {
    ESP_LOGE(TAG, "no memory for the network task: WiFi off");
    return;
  }
  // Before anything that may fail, so that a bad image is always rejected.
  if (runningImagePending()) {
    ESP_LOGW(TAG, "first start of a new image: it must reach the network in %" PRIu32 " s",
             kVerifyTimeoutMs / 1000);
    xTaskCreate(verifyTask, "net_verify", 3072, nullptr, 5, nullptr);
  }

  uint8_t mac[6] = {0};
  esp_read_mac(mac, ESP_MAC_WIFI_STA);
  char hostname[32];
  if (serial_number > 0) {
    snprintf(hostname, sizeof(hostname), "IncuNest-%" PRId32, serial_number);
  } else {
    snprintf(hostname, sizeof(hostname), "incunest-dc-%02x%02x", mac[4], mac[5]);
  }

  NET_TRY(esp_netif_init());
  NET_TRY(esp_event_loop_create_default());
  esp_netif_t *netif = esp_netif_create_default_wifi_sta();
  if (netif == nullptr) {
    ESP_LOGE(TAG, "no WiFi network interface: WiFi off");
    return;
  }
  NET_TRY(esp_netif_set_hostname(netif, hostname));
  wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
  NET_TRY(esp_wifi_init(&init));
  // The credentials stay where the firmware keeps them (mb_wifi): no second
  // copy in the driver's own NVS (the current firmware keeps one).
  NET_TRY(esp_wifi_set_storage(WIFI_STORAGE_RAM));
  NET_TRY(esp_event_handler_register(WIFI_EVENT, WIFI_EVENT_STA_DISCONNECTED, onWifiEvent, nullptr));
  NET_TRY(esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, onIpEvent, nullptr));
  NET_TRY(esp_wifi_set_mode(WIFI_MODE_STA));
  NET_TRY(esp_wifi_start());
  // Mobile hotspots tend to drop stations that sleep.
  NET_TRY(esp_wifi_set_ps(WIFI_PS_NONE));

  WifiCredentials stored;
  if (readStored(&stored)) {
    s_select.setStored(stored);
  }
  wifiCredentialsWipe(&stored);
  s_status.has_stored = s_select.hasStored();
  s_status.started    = true;
  ESP_LOGI(TAG, "WiFi station %s (%02X:%02X:%02X:%02X:%02X:%02X), %s", hostname, mac[0], mac[1],
           mac[2], mac[3], mac[4], mac[5],
           s_status.has_stored ? "network stored in mb_wifi" : "no network stored");
  // The TLS handshake runs on this task: 8 kB of stack (its unused part is in
  // the bench state, net.stack_free).
  if (xTaskCreate(netTask, "net", kNetStack, nullptr, 4, &s_net_task) != pdPASS) {
    ESP_LOGE(TAG, "network task not started: WiFi off");
  }
}
