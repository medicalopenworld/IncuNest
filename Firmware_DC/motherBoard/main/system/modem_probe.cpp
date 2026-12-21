/*
 * Bench probe of the 2G path (E1.4, step 1). See modem_probe.h.
 *
 * What it answers: how much internal RAM is left with WiFi, PPP and a TLS
 * session up at once on the V19. The September 2026 ESP-IDF port was frozen
 * for that, on a board without PSRAM and without TLS; nothing was ever
 * measured on a V19.
 *
 * The modem side follows what that port found on the bench (branch
 * refactor/idf-native-port, gprs_modem.cpp): PPP inside CMUX, an 8 kB UART
 * ring, AT+CGACT=0,1 when the PDP context cannot be set. No AT+SAPBR: on the
 * SIM800 it takes the only PDP context and drops PPP.
 */
#include "system/modem_probe.h"

#include <cstring>

#include "sdkconfig.h"

#if CONFIG_INCUNEST_DC_MODEM_PROBE

#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_modem_api.h"
#include "esp_netif.h"
#include "esp_netif_ppp.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "config/board.h"
#include "incunest_dc_mem.h"
#include "system/power_rails.h"

#if __has_include("Credentials.h")
#include "Credentials.h"
#endif

namespace {

const char *const TAG = "MODEM_PROBE";

// The APN list of the current firmware, in its order (GPRS.h).
constexpr const char *kApns[] = {"onomondo", "TM", "iot.truphone.com"};

constexpr uint32_t kStartDelayMs = 30000; // WiFi and ThingsBoard settle first
constexpr uint32_t kVbatOffMs    = 2500;  // MODEM_PC_OFF_MIN_MS of the current firmware is 2 s
constexpr uint32_t kAtBudgetMs   = 45000; // gsm_at of the hardware test
constexpr uint32_t kSimBudgetMs  = 15000;
// A roaming SIM can be refused by the first networks it tries before one
// takes it: +CREG: 0,3 for a while is not the end.
constexpr uint32_t kNetBudgetMs  = 300000;
constexpr uint32_t kPppBudgetMs  = 75000; // GPRS_PPP_CONNECT_TIMEOUT_MS of the September port
constexpr uint32_t kHoldMs       = 120000;

SemaphoreHandle_t s_lock = nullptr;
ModemProbeStatus s_status = {};
volatile bool s_has_ip = false;

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

template <typename F>
void withStatus(F f)
{
  xSemaphoreTake(s_lock, portMAX_DELAY);
  f(s_status);
  xSemaphoreGive(s_lock);
}

void setStage(const char *stage)
{
  withStatus([&](ModemProbeStatus &s) { s.stage = stage; });
  ESP_LOGI(TAG, "stage: %s", stage);
}

void fail(const char *error)
{
  withStatus([&](ModemProbeStatus &s) { s.error = error; });
  ESP_LOGW(TAG, "stopped: %s", error);
}

void readMem(ModemProbeMem ModemProbeStatus::*where, const char *label)
{
  incunest_dc_mem_t mem;
  incunest_dc_mem_read(&mem);
  withStatus([&](ModemProbeStatus &s) {
    (s.*where).free_b    = static_cast<uint32_t>(mem.internal_free);
    (s.*where).largest_b = static_cast<uint32_t>(mem.internal_largest);
    (s.*where).min_b     = static_cast<uint32_t>(mem.internal_min_free);
  });
  incunest_dc_mem_log(label);
}

// Keeps what is safe inside a JSON string and inside one log line.
void copyClean(char *dst, size_t len, const char *src)
{
  size_t n = 0;
  for (; *src != '\0' && n + 1 < len; ++src) {
    const char c = *src;
    if (c == '\r' || c == '\n') {
      continue;
    }
    dst[n++] = (c >= 0x20 && c < 0x7f && c != '"' && c != '\\') ? c : '?';
  }
  dst[n] = '\0';
}

void onIpEvent(void *, esp_event_base_t, int32_t id, void *)
{
  if (id == IP_EVENT_PPP_GOT_IP) {
    s_has_ip = true;
  } else if (id == IP_EVENT_PPP_LOST_IP) {
    if (s_has_ip) {
      withStatus([](ModemProbeStatus &s) { s.ppp_drops++; });
    }
    s_has_ip = false;
  }
}

// One TLS handshake through the PPP interface, whatever the default route is.
bool tlsOver(esp_netif_t *ppp, const char *host, uint32_t *ms)
{
  struct ifreq ifr = {};
  if (esp_netif_get_netif_impl_name(ppp, ifr.ifr_name) != ESP_OK) {
    return false;
  }
  esp_tls_cfg_t cfg     = {};
  cfg.crt_bundle_attach = esp_crt_bundle_attach;
  cfg.timeout_ms        = 60000;
  cfg.if_name           = &ifr;
  esp_tls_t *tls        = esp_tls_init();
  if (tls == nullptr) {
    return false;
  }
  const uint32_t t0 = nowMs();
  const int ret     = esp_tls_conn_new_sync(host, static_cast<int>(strlen(host)), 443, &cfg, tls);
  *ms               = nowMs() - t0;
  esp_tls_conn_destroy(tls);
  return ret == 1;
}

void probeTask(void *)
{
  vTaskDelay(pdMS_TO_TICKS(kStartDelayMs));
  readMem(&ModemProbeStatus::before, "modem probe: before");

  // --- VBAT of the modem. PWRKEY is tied to GND on the V19: it starts alone.
  setStage("power");
  gsmPowerSet(false);
  vTaskDelay(pdMS_TO_TICKS(kVbatOffMs));
  gsmPowerSet(true);
  const uint32_t power_ms = nowMs();

  esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_PPP();
  esp_netif_t *ppp             = esp_netif_new(&netif_cfg);
  esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, &onIpEvent, nullptr);

  esp_modem_dte_config_t dte        = ESP_MODEM_DTE_DEFAULT_CONFIG();
  dte.uart_config.port_num          = UART_NUM_2;
  // The board names of these two pins are given from the modem side.
  dte.uart_config.tx_io_num         = GSM_UART_RX_PIN;
  dte.uart_config.rx_io_num         = GSM_UART_TX_PIN;
  dte.uart_config.rts_io_num        = -1;
  dte.uart_config.cts_io_num        = -1;
  dte.uart_config.flow_control      = ESP_MODEM_FLOW_CONTROL_NONE; // not wired
  dte.uart_config.baud_rate         = 115200;
  dte.uart_config.rx_buffer_size    = 8192;
  dte.uart_config.tx_buffer_size    = 2048;
  dte.uart_config.event_queue_size  = 30;
  dte.dte_buffer_size               = 4096;
  dte.task_stack_size               = 6144;
  dte.task_priority                 = 5;
  esp_modem_dce_config_t dce_cfg    = ESP_MODEM_DCE_DEFAULT_CONFIG(kApns[0]);
  esp_modem_dce_t *dce = esp_modem_new_dev(ESP_MODEM_DCE_SIM800, &dte, &dce_cfg, ppp);
  if (ppp == nullptr || dce == nullptr) {
    fail("no modem device");
    gsmPowerSet(false);
    vTaskDelete(nullptr);
  }

  bool ok = false;
  do {
    // --- AT
    setStage("at");
    bool at = false;
    while (nowMs() - power_ms < kAtBudgetMs) {
      if (esp_modem_sync(dce) == ESP_OK) {
        at = true;
        break;
      }
      vTaskDelay(pdMS_TO_TICKS(500));
    }
    withStatus([&](ModemProbeStatus &s) {
      s.at_ok = at;
      s.at_ms = nowMs() - power_ms;
    });
    if (!at) {
      fail("no answer to AT");
      break;
    }
    char text[CONFIG_ESP_MODEM_C_API_STR_MAX] = {};
    if (esp_modem_get_module_name(dce, text) == ESP_OK) {
      withStatus([&](ModemProbeStatus &s) { copyClean(s.module, sizeof(s.module), text); });
    }

    // --- SIM. No PIN is ever sent here: a wrong one costs an attempt.
    setStage("sim");
    bool sim = false;
    for (uint32_t t0 = nowMs(); nowMs() - t0 < kSimBudgetMs; vTaskDelay(pdMS_TO_TICKS(1000))) {
      bool pin_ok = false;
      if (esp_modem_read_pin(dce, &pin_ok) == ESP_OK && pin_ok) {
        sim = true;
        break;
      }
    }
    withStatus([&](ModemProbeStatus &s) { s.sim_ready = sim; });
    if (!sim) {
      fail("SIM not ready (missing, or it asks for a PIN)");
      break;
    }

    memset(text, 0, sizeof(text));
    if (esp_modem_at(dce, "AT+CCID", text, 2000) == ESP_OK) {
      withStatus([&](ModemProbeStatus &s) { copyClean(s.ccid, sizeof(s.ccid), text); });
    }

    // --- Network
    setStage("network");
    bool registered = false;
    const uint32_t net_t0 = nowMs();
    for (uint32_t t0 = nowMs(); nowMs() - t0 < kNetBudgetMs; vTaskDelay(pdMS_TO_TICKS(2000))) {
      int rssi = -1;
      int ber  = -1;
      if (esp_modem_get_signal_quality(dce, &rssi, &ber) == ESP_OK) {
        withStatus([&](ModemProbeStatus &s) {
          s.csq = rssi;
          s.ber = ber;
        });
      }
      memset(text, 0, sizeof(text));
      if (esp_modem_at(dce, "AT+CREG?", text, 2000) == ESP_OK) {
        withStatus([&](ModemProbeStatus &s) { copyClean(s.creg, sizeof(s.creg), text); });
        // "+CREG: <n>,<stat>": 1 = home network, 5 = roaming.
        const char *comma = strchr(text, ',');
        if (comma != nullptr && (comma[1] == '1' || comma[1] == '5')) {
          registered = true;
        }
      }
      memset(text, 0, sizeof(text));
      if (esp_modem_at(dce, "AT+COPS?", text, 5000) == ESP_OK) {
        withStatus([&](ModemProbeStatus &s) { copyClean(s.cops, sizeof(s.cops), text); });
      }
      withStatus([&](ModemProbeStatus &s) { s.net_ms = nowMs() - net_t0; });
      if (registered) {
        break;
      }
    }
    memset(text, 0, sizeof(text));
    int act = 0;
    if (esp_modem_get_operator_name(dce, text, &act) == ESP_OK) {
      withStatus([&](ModemProbeStatus &s) { copyClean(s.oper, sizeof(s.oper), text); });
    }
    if (!registered) {
      fail("not registered in the network");
      break;
    }
    readMem(&ModemProbeStatus::modem_on, "modem probe: modem on");

    // --- PPP inside CMUX, one APN after another
    setStage("ppp");
    bool up = false;
    for (const char *apn : kApns) {
      if (esp_modem_set_apn(dce, apn) != ESP_OK) {
        // A context left active refuses AT+CGDCONT: close it and try once more.
        memset(text, 0, sizeof(text));
        esp_modem_at(dce, "AT+CGACT=0,1", text, 10000);
        if (esp_modem_set_apn(dce, apn) != ESP_OK) {
          ESP_LOGW(TAG, "APN %s not accepted", apn);
          continue;
        }
      }
      const uint32_t t0 = nowMs();
      if (esp_modem_set_mode(dce, ESP_MODEM_MODE_CMUX) != ESP_OK) {
        ESP_LOGW(TAG, "CMUX not entered with APN %s", apn);
        esp_modem_set_mode(dce, ESP_MODEM_MODE_COMMAND);
        vTaskDelay(pdMS_TO_TICKS(10000));
        continue;
      }
      while (!s_has_ip && nowMs() - t0 < kPppBudgetMs) {
        vTaskDelay(pdMS_TO_TICKS(200));
      }
      if (s_has_ip) {
        up = true;
        withStatus([&](ModemProbeStatus &s) {
          s.ppp_up = true;
          s.ppp_ms = nowMs() - t0;
          copyClean(s.apn, sizeof(s.apn), apn);
        });
        break;
      }
      ESP_LOGW(TAG, "no address with APN %s", apn);
      esp_modem_set_mode(dce, ESP_MODEM_MODE_COMMAND);
      vTaskDelay(pdMS_TO_TICKS(10000));
    }
    if (!up) {
      fail("PPP did not come up with any APN");
      break;
    }
    readMem(&ModemProbeStatus::ppp, "modem probe: ppp up");

    // --- TLS through PPP: the own server first, a public one if it does not
    // answer on 443. Only the handshake; nothing is sent.
    setStage("tls");
    uint32_t tls_ms = 0;
    bool tls_ok     = false;
    char tls_host   = '-';
#if defined(DC_TB_HOST)
    tls_ok = tlsOver(ppp, DC_TB_HOST, &tls_ms);
    if (tls_ok) {
      tls_host = 'o';
    }
#endif
    if (!tls_ok) {
      tls_ok = tlsOver(ppp, "www.espressif.com", &tls_ms);
      if (tls_ok) {
        tls_host = 'p';
      }
    }
    withStatus([&](ModemProbeStatus &s) {
      s.tls_ok   = tls_ok;
      s.tls_ms   = tls_ms;
      s.tls_host = tls_host;
    });
    readMem(&ModemProbeStatus::tls, "modem probe: after tls");
    if (!tls_ok) {
      fail("no TLS handshake over PPP");
    }

    // --- Hold the link: the signal is read through the CMUX command channel.
    setStage("hold");
    for (uint32_t t0 = nowMs(); nowMs() - t0 < kHoldMs; vTaskDelay(pdMS_TO_TICKS(10000))) {
      int rssi = -1;
      int ber  = -1;
      if (esp_modem_get_signal_quality(dce, &rssi, &ber) == ESP_OK) {
        withStatus([&](ModemProbeStatus &s) {
          s.csq = rssi;
          s.ber = ber;
        });
      }
    }
    readMem(&ModemProbeStatus::hold_end, "modem probe: hold end");
    ok = tls_ok;
  } while (false);

  // --- Down: PPP closed, the device freed and VBAT off, as the board was.
  esp_modem_set_mode(dce, ESP_MODEM_MODE_COMMAND);
  esp_modem_destroy(dce);
  esp_event_handler_unregister(IP_EVENT, ESP_EVENT_ANY_ID, &onIpEvent);
  esp_netif_destroy(ppp);
  gsmPowerSet(false);
  vTaskDelay(pdMS_TO_TICKS(2000));
  readMem(&ModemProbeStatus::after, "modem probe: after");
  setStage(ok ? "done" : "failed");
  ESP_LOGI(TAG, "task stack never used: %u B",
           static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
  vTaskDelete(nullptr);
}

} // namespace

void modemProbeStart()
{
  s_lock = xSemaphoreCreateMutex();
  s_status.enabled  = true;
  s_status.stage    = "waiting";
  s_status.error    = "";
  s_status.csq      = -1;
  s_status.ber      = -1;
  s_status.tls_host = '-';
  xTaskCreate(&probeTask, "modem_probe", 8192, nullptr, 4, nullptr);
}

ModemProbeStatus modemProbeStatus()
{
  ModemProbeStatus copy;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  copy = s_status;
  xSemaphoreGive(s_lock);
  return copy;
}

#else // CONFIG_INCUNEST_DC_MODEM_PROBE

void modemProbeStart() {}

ModemProbeStatus modemProbeStatus()
{
  ModemProbeStatus status = {};
  status.stage    = "off";
  status.error    = "";
  status.csq      = -1;
  status.ber      = -1;
  status.tls_host = '-';
  return status;
}

#endif
