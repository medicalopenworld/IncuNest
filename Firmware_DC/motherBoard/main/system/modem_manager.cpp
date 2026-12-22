/*
 * The 2G link of the motherBoard (E1.4). See modem_manager.h.
 *
 * The modem side follows what the September 2026 ESP-IDF port found on the
 * bench (branch refactor/idf-native-port, gprs_modem.cpp): PPP inside CMUX,
 * so the signal can be read with the link up; an 8 kB UART ring; AT+CGACT=0,1
 * when the PDP context cannot be set. No AT+SAPBR: on the SIM800 it takes the
 * only PDP context and drops PPP.
 *
 * The modem device is created when VBAT goes on and destroyed when it goes
 * off: a modem that lost its power is in command mode again, whatever the
 * old device believed.
 */
#include "system/modem_manager.h"

#include <cstring>

#include "sdkconfig.h"

#if CONFIG_INCUNEST_DC_MODEM

#include "esp_crt_bundle.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_modem_api.h"
#include "esp_netif.h"
#include "esp_netif_ppp.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "esp_tls.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

#include "config/board.h"
#include "incunest_dc_mem.h"
#include "modem_link.h"
#include "modules/comm/gprs_boot_policy.h"
#include "system/power_rails.h"

#if CONFIG_INCUNEST_DC_MODEM_TLS_PROBE && __has_include("Credentials.h")
#include "Credentials.h"
#endif

namespace {

const char *const TAG = "MODEM";

constexpr uint32_t kStepMs       = 200;
constexpr uint32_t kStartDelayMs = 5000; // the rest of the board starts first
constexpr int kStackBytes        = 6144;

SemaphoreHandle_t s_lock   = nullptr;
ModemManagerStatus s_status = {};
volatile bool s_has_ip      = false;
// Set while a dial is under way or up: an IP_EVENT_PPP_GOT_IP delivered after
// the hang-up of a timed-out dial must not be taken for a working link.
volatile bool s_dialing     = false;
volatile bool s_retry_now   = false;

// The last valid reading of the network clock, not taken yet. Under s_lock.
bool s_clock_new      = false;
uint32_t s_clock_epoch = 0;
int s_clock_quarters  = 0;
int64_t s_clock_us    = 0; // esp_timer when it was read

esp_netif_t *s_ppp      = nullptr;
esp_modem_dce_t *s_dce  = nullptr;
bool s_in_cmux          = false;

uint32_t nowMs() { return static_cast<uint32_t>(esp_timer_get_time() / 1000); }

template <typename F>
void withStatus(F f)
{
  xSemaphoreTake(s_lock, portMAX_DELAY);
  f(s_status);
  xSemaphoreGive(s_lock);
}

uint32_t internalFree()
{
  incunest_dc_mem_t mem;
  incunest_dc_mem_read_counters(&mem);
  withStatus([&](ModemManagerStatus &s) { s.mem_min_b = static_cast<uint32_t>(mem.internal_min_free); });
  return static_cast<uint32_t>(mem.internal_free);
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
    s_has_ip = s_dialing;
  } else if (id == IP_EVENT_PPP_LOST_IP) {
    s_has_ip = false;
  }
}

bool at(const char *cmd, char *out, int timeout_ms)
{
  memset(out, 0, CONFIG_ESP_MODEM_C_API_STR_MAX);
  return esp_modem_at(s_dce, cmd, out, timeout_ms) == ESP_OK;
}

void powerOn()
{
  gsmPowerSet(true);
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
  esp_modem_dce_config_t dce_cfg    = ESP_MODEM_DCE_DEFAULT_CONFIG(modemApn(0));
  s_dce     = esp_modem_new_dev(ESP_MODEM_DCE_SIM800, &dte, &dce_cfg, s_ppp);
  s_in_cmux = false;
  s_has_ip  = false;
  if (s_dce == nullptr) {
    ESP_LOGE(TAG, "modem device not created");
  }
}

void hangUp()
{
  if (s_dce != nullptr && s_in_cmux) {
    esp_modem_set_mode(s_dce, ESP_MODEM_MODE_COMMAND);
  }
  s_dialing = false;
  s_in_cmux = false;
  s_has_ip  = false;
}

void powerCut()
{
  hangUp();
  if (s_dce != nullptr) {
    esp_modem_destroy(s_dce);
    s_dce = nullptr;
  }
  gsmPowerSet(false);
}

bool dial(size_t apn_index)
{
  const char *apn = modemApn(apn_index);
  char text[CONFIG_ESP_MODEM_C_API_STR_MAX];
  if (esp_modem_set_apn(s_dce, apn) != ESP_OK) {
    // A context left active refuses AT+CGDCONT: close it and try once more.
    at("AT+CGACT=0,1", text, 10000);
    if (esp_modem_set_apn(s_dce, apn) != ESP_OK) {
      ESP_LOGW(TAG, "APN %s not accepted", apn);
      return false;
    }
  }
  s_dialing = true; // before CMUX: PPP may get its address while it is entered
  if (esp_modem_set_mode(s_dce, ESP_MODEM_MODE_CMUX) != ESP_OK) {
    ESP_LOGW(TAG, "CMUX not entered with APN %s", apn);
    esp_modem_set_mode(s_dce, ESP_MODEM_MODE_COMMAND);
    s_dialing = false;
    s_has_ip  = false;
    return false;
  }
  s_in_cmux = true;
  return true;
}

#if CONFIG_INCUNEST_DC_MODEM_TLS_PROBE
// Bench: one TLS handshake through the PPP interface, whatever the default
// route is. Only the handshake; nothing is sent.
bool tlsOver(const char *host, uint32_t *ms)
{
  struct ifreq ifr = {};
  if (esp_netif_get_netif_impl_name(s_ppp, ifr.ifr_name) != ESP_OK) {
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

void tlsProbe()
{
  uint32_t ms = 0;
  bool ok     = false;
#if defined(DC_TB_HOST)
  ok = tlsOver(DC_TB_HOST, &ms);
#endif
  if (!ok) {
    ok = tlsOver("www.espressif.com", &ms);
  }
  const uint32_t free_b = internalFree();
  withStatus([&](ModemManagerStatus &s) {
    s.tls_done  = true;
    s.tls_ok    = ok;
    s.tls_ms    = ms;
    s.mem_tls_b = free_b;
  });
  ESP_LOGI(TAG, "TLS through PPP: %s in %u ms", ok ? "ok" : "FAILED", static_cast<unsigned>(ms));
}
#endif

// Reads the clock of the modem. Returns how long to the next reading.
uint32_t readClock(char *text)
{
  uint32_t epoch = 0;
  int quarters   = 0;
  const bool got   = at("AT+CCLK?", text, 2000);
  const int64_t us = esp_timer_get_time();
  const bool valid = got && modemParseCclk(text, &epoch, &quarters);
  withStatus([&](ModemManagerStatus &s) {
    s.clock_reads++;
    copyClean(s.cclk, sizeof(s.cclk), got ? text : "no answer");
    if (valid) {
      s.clock_valid++;
      s_clock_new      = true;
      s_clock_epoch    = epoch;
      s_clock_quarters = quarters;
      s_clock_us       = us;
    }
  });
  return modemClockNextMs(valid, quarters);
}

void modemTask(void *)
{
  vTaskDelay(pdMS_TO_TICKS(kStartDelayMs));
  esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_PPP();
  s_ppp                        = esp_netif_new(&netif_cfg);
  esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, &onIpEvent, nullptr);
  const uint32_t mem_off = internalFree();
  withStatus([&](ModemManagerStatus &s) { s.mem_off_b = mem_off; });

  ModemLink link;
  modemLinkInit(&link, nowMs());
  ModemLinkIn in       = {};
  ModemPhase was_phase = link.phase;
  uint32_t phase_ms    = nowMs();
  uint32_t dial_ms     = 0;
  uint32_t clock_ms    = 0; // last reading of the network clock
  uint32_t clock_wait  = 0; // 0: read it as soon as the link is up
  bool tls_probed      = false;
  char text[CONFIG_ESP_MODEM_C_API_STR_MAX];

  for (;;) {
    in.now_ms = nowMs();
    if (s_retry_now) {
      s_retry_now = false;
      modemLinkRetryNow(&link, in.now_ms);
    }
    in.ppp_up = s_has_ip;
    const ModemLinkOut out = modemLinkStep(&link, in);
    in.done     = out.action;
    in.ok       = false;
    in.sim      = ModemSim::Unknown;
    in.reg_stat = kModemRegUnknown;

    switch (out.action) {
    case ModemDo::PowerOn:
      powerOn();
      withStatus([](ModemManagerStatus &s) {
        s.csq = -1;
        s.reg_stat = -1;
        s.apn[0] = '\0';
      });
      break;
    case ModemDo::PowerCut:
      powerCut();
      // A modem that is off has no signal and no registration: the hardware
      // test must not judge it on the last answers it gave.
      withStatus([](ModemManagerStatus &s) {
        s.csq      = -1;
        s.reg_stat = -1;
      });
      break;
    case ModemDo::Sync:
      in.ok = s_dce != nullptr && esp_modem_sync(s_dce) == ESP_OK;
      break;
    case ModemDo::ReadSim:
      if (s_dce != nullptr && at("AT+CPIN?", text, 2000)) {
        in.sim = modemParseCpin(text);
      }
      break;
    case ModemDo::ReadNetwork:
      if (s_dce != nullptr) {
        int rssi = -1;
        int ber  = -1;
        if (esp_modem_get_signal_quality(s_dce, &rssi, &ber) == ESP_OK) {
          withStatus([&](ModemManagerStatus &s) { s.csq = rssi; });
        }
        // The ICCID is read when the SIM is ready; if that one answer was
        // lost, it is asked again here, or the SIM step would wait for ever.
        bool no_ccid = false;
        withStatus([&](ModemManagerStatus &s) { no_ccid = s.ccid[0] == '\0'; });
        if (no_ccid && at("AT+CCID", text, 2000)) {
          withStatus([&](ModemManagerStatus &s) { copyClean(s.ccid, sizeof(s.ccid), text); });
        }
        if (at("AT+CREG?", text, 2000)) {
          in.reg_stat = modemParseCreg(text);
          if (in.reg_stat != kModemRegUnknown) {
            withStatus([&](ModemManagerStatus &s) { s.reg_stat = in.reg_stat; });
          }
        }
      }
      break;
    case ModemDo::Dial:
      dial_ms = nowMs();
      in.ok   = s_dce != nullptr && dial(out.apn_index);
      break;
    case ModemDo::HangUp:
      hangUp();
      break;
    case ModemDo::Nothing:
      break;
    }

    if (link.phase != was_phase) {
      const uint32_t spent = nowMs() - phase_ms;
      ESP_LOGI(TAG, "%s -> %s%s%s (%u ms)", modemPhaseName(was_phase), modemPhaseName(link.phase),
               link.fault != ModemFault::None ? ", " : "", modemFaultName(link.fault),
               static_cast<unsigned>(spent));
      if (was_phase == ModemPhase::Boot && link.phase == ModemPhase::Sim) {
        withStatus([&](ModemManagerStatus &s) {
          s.boot_ms  = spent;
          s.answered = true;
        });
        if (esp_modem_get_module_name(s_dce, text) == ESP_OK) {
          withStatus([&](ModemManagerStatus &s) { copyClean(s.module, sizeof(s.module), text); });
        }
        // The modem takes the clock of the network only with AT+CLTS=1, kept
        // in its own memory and applied when it starts: written once in the
        // life of the modem. The current firmware relies on what is stored.
        if (at("AT+CLTS?", text, 2000) && strstr(text, "+CLTS: 0") != nullptr) {
          const bool set  = at("AT+CLTS=1", text, 2000);
          const bool kept = set && at("AT&W", text, 5000);
          ESP_LOGI(TAG, "network clock switched on in the modem: %s", kept ? "stored" : "FAILED");
        }
        clock_wait = 0;
        memset(text, 0, sizeof(text));
        if (esp_modem_get_imei(s_dce, text) == ESP_OK) {
          withStatus([&](ModemManagerStatus &s) { copyClean(s.imei, sizeof(s.imei), text); });
        }
      }
      if (was_phase == ModemPhase::Sim && link.phase == ModemPhase::Network) {
        withStatus([](ModemManagerStatus &s) { s.sim_ready = true; });
        if (at("AT+CCID", text, 2000)) {
          withStatus([&](ModemManagerStatus &s) { copyClean(s.ccid, sizeof(s.ccid), text); });
        }
      }
      if (was_phase == ModemPhase::Network && link.phase == ModemPhase::Dial) {
        int act = 0;
        memset(text, 0, sizeof(text));
        const bool named      = esp_modem_get_operator_name(s_dce, text, &act) == ESP_OK;
        const uint32_t free_b = internalFree();
        withStatus([&](ModemManagerStatus &s) {
          s.net_ms   = spent;
          s.mem_on_b = free_b;
          if (named) {
            copyClean(s.oper, sizeof(s.oper), text);
          }
        });
      }
      if (link.phase == ModemPhase::Online) {
        const uint32_t free_b = internalFree();
        withStatus([&](ModemManagerStatus &s) {
          s.dial_ms   = nowMs() - dial_ms;
          s.mem_ppp_b = free_b;
          copyClean(s.apn, sizeof(s.apn), modemApn(link.apn_index));
        });
#if CONFIG_INCUNEST_DC_MODEM_TLS_PROBE
        if (!tls_probed) {
          tls_probed = true;
          tlsProbe();
        }
#endif
      }
      was_phase = link.phase;
      phase_ms  = nowMs();
    }
    (void)tls_probed;
    if (link.phase == ModemPhase::Online && s_dce != nullptr &&
        (clock_wait == 0 || static_cast<uint32_t>(nowMs() - clock_ms) >= clock_wait)) {
      clock_wait = readClock(text);
      clock_ms   = nowMs();
    }

    const uint32_t retry_s = (modemLinkRetryInMs(&link, nowMs()) + 999) / 1000;
    const int stack_free   = static_cast<int>(uxTaskGetStackHighWaterMark(nullptr));
    internalFree();
    withStatus([&](ModemManagerStatus &s) {
      s.phase      = modemPhaseName(link.phase);
      s.fault      = modemFaultName(link.fault);
      s.retry_in_s = retry_s;
      s.ppp_up     = s_has_ip;
      s.tries      = link.tries;
      s.onlines    = link.onlines;
      s.drops      = link.drops;
      s.fails      = link.fails;
      s.stack_free = stack_free;
      s.sim_pin    = link.fault == ModemFault::PinNeeded;
      s.shown      = static_cast<uint8_t>(modemLinkShown(true, &link));
    });
    vTaskDelay(pdMS_TO_TICKS(kStepMs));
  }
}

} // namespace

void modemManagerStart()
{
  s_status.enabled  = true;
  s_status.phase    = "off";
  s_status.fault    = "";
  s_status.csq      = -1;
  s_status.reg_stat = -1;
  // Made last: until then modemManagerStatus() answers "not started".
  s_lock = xSemaphoreCreateMutex();
  // After a crash the 2G stays off for the session, as in the current
  // firmware: if the modem code brought the board down, it does not get the
  // chance to do it again at once. A restart by software is not a crash.
  // The same after a brownout: the modem draws peaks of about 2 A, and a
  // supply that cannot give them would restart the board for ever.
  if (gprs_boot_policy_disable_gprs(static_cast<int>(esp_reset_reason())) ||
      esp_reset_reason() == ESP_RST_BROWNOUT) {
    s_status.crash_hold = true;
    ESP_LOGW(TAG, "2G off for this session: the last reset was a crash or a brownout");
    return;
  }
  // Starting from now, not "off": the task waits kStartDelayMs before its
  // first step, and the display would say the 2G is off meanwhile.
  withStatus([](ModemManagerStatus &s) { s.shown = static_cast<uint8_t>(ModemShown::Starting); });
  xTaskCreate(&modemTask, "modem", kStackBytes, nullptr, 4, nullptr);
}

void modemManagerRetryNow() { s_retry_now = true; }

bool modemManagerTakeNetworkTime(uint32_t *epoch_utc, int *quarters)
{
  if (s_lock == nullptr) {
    return false;
  }
  xSemaphoreTake(s_lock, portMAX_DELAY);
  const bool fresh = s_clock_new;
  s_clock_new      = false;
  if (fresh) {
    *epoch_utc = s_clock_epoch + static_cast<uint32_t>((esp_timer_get_time() - s_clock_us) / 1000000);
    *quarters  = s_clock_quarters;
  }
  xSemaphoreGive(s_lock);
  return fresh;
}

ModemManagerStatus modemManagerStatus()
{
  ModemManagerStatus copy = {};
  // The communication task asks from its start, maybe before
  // modemManagerStart() has made the lock: the modem has not started yet.
  if (s_lock == nullptr) {
    copy.phase    = "off";
    copy.fault    = "";
    copy.csq      = -1;
    copy.reg_stat = -1;
    return copy;
  }
  xSemaphoreTake(s_lock, portMAX_DELAY);
  copy = s_status;
  xSemaphoreGive(s_lock);
  return copy;
}

#else // CONFIG_INCUNEST_DC_MODEM

void modemManagerStart() {}
void modemManagerRetryNow() {}
bool modemManagerTakeNetworkTime(uint32_t *, int *) { return false; }

ModemManagerStatus modemManagerStatus()
{
  ModemManagerStatus status = {};
  status.phase    = "off";
  status.fault    = "";
  status.csq      = -1;
  status.reg_stat = -1;
  return status;
}

#endif
