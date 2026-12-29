#include "system/tb_client.h"
#include "crash_reporter.h"
#include "hw_test.h"
#include "ppg_snapshot.h"

#include <cmath>
#include <cstdio>
#include <cstring>

#include "esp_app_desc.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "mqtt_client.h"
#include "nvs.h"
#include "sdkconfig.h"

#include "control_types.h"
#include "settings_keys.h"
#include "tb_provision.h"
#include "tb_rpc.h"
#include "tb_telemetry.h"
#include "usage_hours.h"

#include "modules/actuators/actuators_module.h"
#include "modules/alarms/alarms_module.h"
#include "modules/sensors/sensors_module.h"
#include "protocol/CommTask.h"
#include "modules/util/therapy_off_edge.h"
#include "sim_activation.h"
#include "system/board_sensors.h"
#include "system/modem_manager.h"
#include "system/remote_restart.h"
#include "system/stored_settings.h"
#include "system/tb_ota_client.h"
#include "system/wifi_manager.h"

#if DC_HAVE_TB_CREDENTIALS
#include "Credentials.h" // motherBoard/Credentials.h: local, never versioned
#endif

namespace {

using settings_keys::KEY_PROVISIONED;
using settings_keys::KEY_TOKEN;
using settings_keys::NS_GPRS;

const char *TAG = "TB";

#if defined(CONFIG_INCUNEST_DC_TB) && CONFIG_INCUNEST_DC_TB
constexpr bool kEnabled  = true;
constexpr uint32_t kPort = CONFIG_INCUNEST_DC_TB_PORT;
#if CONFIG_INCUNEST_DC_TB_PLAIN_BENCH
constexpr const char *kTransportName = "PLAIN, bench only";
#else
constexpr const char *kTransportName = "TLS";
#endif
#else
constexpr bool kEnabled  = false;
constexpr uint32_t kPort = 0;
constexpr const char *kTransportName = "off";
#endif

// The host is kept out of the repository, as in the current firmware.
#if defined(DC_TB_HOST)
constexpr const char *kHost = DC_TB_HOST;
#else
constexpr const char *kHost = nullptr;
#endif

#if defined(DC_TB_PROVISION_DEVICE_KEY) && defined(DC_TB_PROVISION_DEVICE_SECRET)
constexpr bool kSecrets = true;
constexpr const char *kProvisionKey    = DC_TB_PROVISION_DEVICE_KEY;
constexpr const char *kProvisionSecret = DC_TB_PROVISION_DEVICE_SECRET;
#else
constexpr bool kSecrets = false;
constexpr const char *kProvisionKey    = nullptr;
constexpr const char *kProvisionSecret = nullptr;
#endif

constexpr int kHwNum      = 19;  // IncuNest-DC supports the V19 only (config/board.h)
constexpr char kHwRevision = 'A'; // HW_REVISION of the current firmware
constexpr uint32_t kLoopMs        = 100;
constexpr uint32_t kTaskStack     = 6144;
constexpr size_t kMsgMax          = 2048;
constexpr size_t kAnswerMax       = 512;
// A connection that neither opens nor fails within this time is given up
// (esp-mqtt reports a failed connect with a DISCONNECTED event; this is the
// guard for anything it does not report).
constexpr uint32_t kConnectTimeoutMs = 40000;
// The same over the 2G, where the TLS handshake alone may take many seconds.
constexpr uint32_t kConnectTimeout2gMs = 90000;
constexpr uint32_t kStableMs           = 5 * 60 * 1000;
// Keep-alive, s. Over the 2G as MQTT_KEEPALIVE of the current firmware: every
// ping is a burst of the modem that is heard in the speaker.
constexpr int kKeepaliveS   = 60;
constexpr int kKeepalive2gS = 120;

enum class Mode : uint8_t { None, Provision, Session };

// Events of the MQTT task, handed to the client task under s_ev_mux.
portMUX_TYPE s_ev_mux     = portMUX_INITIALIZER_UNLOCKED;
bool s_ev_connected       = false;
// The crash report waiting for its PUBACK (-1: none), and the message id of
// the last PUBACK of this connection (-1: none). The PUBACK can come before
// the client task has stored the id esp_mqtt_client_publish returned (the
// MQTT task runs as soon as the publish releases its lock), so the handler
// records every id and the client task compares. Under s_ev_mux.
int s_crash_msg_id         = -1;
int s_ev_acked_msg_id      = -1;
bool s_ev_disconnected    = false;
bool s_ev_refused         = false;
int s_ev_refusal_code     = 0;
bool s_ev_answer          = false;
char s_ev_answer_buf[kAnswerMax + 1];

// Server-side RPC requests, from the MQTT task to the client task. Handled in
// the client task, never in the MQTT callback: the answer is published there.
struct RpcRequest {
  char id[kTbRpcIdMax + 1];
  char payload[kTbRpcPayloadMax + 1];
};
constexpr UBaseType_t kRpcQueueLen = 2;
QueueHandle_t s_rpc_queue          = nullptr;

portMUX_TYPE s_st_mux     = portMUX_INITIALIZER_UNLOCKED;
TbClientStatus s_status   = {};

int32_t s_serial                 = 0;
esp_mqtt_client_handle_t s_client = nullptr;
Mode s_mode                      = Mode::None;
char s_token[kTbTokenMax + 1]    = {};
bool s_has_token                 = false;
TbProvisionPolicy s_policy;
TbPublishSchedule s_schedule;
TbTelemetryState s_tel_state;
uint32_t s_next_try_ms           = 0;
uint32_t s_fails                 = 0;            // connections that failed in a row
TbPath s_path                    = TbPath::None; // of the current client
TherapyOffEdge s_off_edge;                       // a therapy switched off and not told yet
bool s_refusal_logged            = false;
uint32_t s_started_ms            = 0;     // when the current client was started
bool s_open                      = false; // the broker accepted the current client
uint32_t s_connected_ms          = 0;     // when it did
bool s_requested                 = false; // a provisioning request went out on it
char s_msg[kMsgMax];

uint32_t nowMs()
{
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

template <typename F>
void withStatus(F f)
{
  portENTER_CRITICAL(&s_st_mux);
  f(s_status);
  portEXIT_CRITICAL(&s_st_mux);
}

void setState(TbClientState st)
{
  withStatus([&](TbClientStatus &s) { s.state = st; });
}

// ---- Token in NVS (mb_gprs, shared with the current firmware) ---------------

void loadToken()
{
  s_has_token = false;
  memset(s_token, 0, sizeof(s_token));
  nvs_handle_t h = 0;
  if (nvs_open(NS_GPRS, NVS_READONLY, &h) != ESP_OK) {
    return;
  }
  uint8_t provisioned = 0;
  size_t len          = sizeof(s_token);
  if (nvs_get_u8(h, KEY_PROVISIONED, &provisioned) == ESP_OK && provisioned != 0 &&
      nvs_get_str(h, KEY_TOKEN, s_token, &len) == ESP_OK && s_token[0] != '\0') {
    s_has_token = true;
  } else {
    memset(s_token, 0, sizeof(s_token));
  }
  nvs_close(h);
}

bool storeToken(const char *token)
{
  nvs_handle_t h = 0;
  if (nvs_open(NS_GPRS, NVS_READWRITE, &h) != ESP_OK) {
    return false;
  }
  bool ok = nvs_set_str(h, KEY_TOKEN, token) == ESP_OK && nvs_set_u8(h, KEY_PROVISIONED, 1) == ESP_OK &&
            nvs_commit(h) == ESP_OK;
  nvs_close(h);
  return ok;
}

// ---- MQTT ------------------------------------------------------------------

void onMqttEvent(void *, esp_event_base_t, int32_t id, void *data)
{
  const auto *e = static_cast<esp_mqtt_event_handle_t>(data);
  portENTER_CRITICAL(&s_ev_mux);
  switch (static_cast<esp_mqtt_event_id_t>(id)) {
    case MQTT_EVENT_CONNECTED:
      s_ev_connected = true;
      break;
    case MQTT_EVENT_DISCONNECTED:
      s_ev_disconnected = true;
      break;
    case MQTT_EVENT_PUBLISHED:
      // Only QoS 1 publishes give this event, and the crash report is the
      // only one: one id is enough.
      if (e != nullptr) {
        s_ev_acked_msg_id = e->msg_id;
      }
      break;
    case MQTT_EVENT_ERROR:
      if (e != nullptr && e->error_handle != nullptr &&
          e->error_handle->error_type == MQTT_ERROR_TYPE_CONNECTION_REFUSED) {
        s_ev_refused      = true;
        s_ev_refusal_code = static_cast<int>(e->error_handle->connect_return_code);
      }
      break;
    case MQTT_EVENT_DATA:
      // The provisioning answer, or (in a session) an RPC request below. It
      // must come in one piece and fit; anything else is dropped (the policy
      // asks again).
      if (e != nullptr && e->current_data_offset == 0 && e->data_len == e->total_data_len &&
          e->data_len > 0 && static_cast<size_t>(e->data_len) <= kAnswerMax &&
          e->topic_len == static_cast<int>(sizeof(kTbProvisionResponseTopic) - 1) &&
          memcmp(e->topic, kTbProvisionResponseTopic, sizeof(kTbProvisionResponseTopic) - 1) == 0) {
        memcpy(s_ev_answer_buf, e->data, static_cast<size_t>(e->data_len));
        s_ev_answer_buf[e->data_len] = '\0';
        s_ev_answer                  = true;
      }
      break;
    default:
      break;
  }
  portEXIT_CRITICAL(&s_ev_mux);

  if (static_cast<esp_mqtt_event_id_t>(id) == MQTT_EVENT_DATA && tbOtaOnMqttData(e)) {
    return; // fw_* attributes or a chunk of an image
  }
  if (static_cast<esp_mqtt_event_id_t>(id) == MQTT_EVENT_DATA && e != nullptr && s_rpc_queue != nullptr &&
      e->topic != nullptr && e->topic_len > 0) {
    static RpcRequest req; // the MQTT task only
    if (!tbRpcRequestId(e->topic, static_cast<size_t>(e->topic_len), req.id, sizeof(req.id))) {
      return; // not an RPC request (the provisioning answer, above)
    }
    const bool whole = e->current_data_offset == 0 && e->data_len == e->total_data_len && e->data_len > 0 &&
                       static_cast<size_t>(e->data_len) <= kTbRpcPayloadMax;
    if (whole) {
      memcpy(req.payload, e->data, static_cast<size_t>(e->data_len));
      req.payload[e->data_len] = '\0';
    }
    if (whole && xQueueSend(s_rpc_queue, &req, 0) == pdTRUE) {
      withStatus([](TbClientStatus &s) { s.rpc_received++; });
    } else {
      withStatus([](TbClientStatus &s) { s.rpc_dropped++; });
    }
    memset(&req, 0, sizeof(req)); // a setWifi carries a password
  }
}

void clearEvents()
{
  portENTER_CRITICAL(&s_ev_mux);
  s_ev_connected    = false;
  s_ev_disconnected = false;
  s_ev_refused      = false;
  s_ev_answer       = false;
  s_crash_msg_id    = -1; // a report not yet confirmed is sent again on the next connection
  s_ev_acked_msg_id = -1;
  memset(s_ev_answer_buf, 0, sizeof(s_ev_answer_buf));
  portEXIT_CRITICAL(&s_ev_mux);
}

void stopClient()
{
  if (s_client != nullptr) {
    esp_mqtt_client_stop(s_client);
    esp_mqtt_client_destroy(s_client);
    s_client = nullptr;
  }
  if (s_mode == Mode::Session && tbClientStatus().state == TbClientState::Connected) {
    withStatus([](TbClientStatus &s) { s.disconnects++; });
  }
  if (s_rpc_queue != nullptr) {
    xQueueReset(s_rpc_queue); // a request of a closed connection is not answered
  }
  tbOtaDisconnected();
  ppgSnapshotDisconnected();
  s_mode      = Mode::None;
  s_open      = false;
  s_requested = false;
  s_schedule.disconnected();
  s_tel_state = tbStateForNewConnection(s_tel_state);
  clearEvents();
}

// The current client ended without success: the next try waits.
void retryLater(uint32_t now)
{
  s_fails++;
  s_next_try_ms = now + tbRetryMs(s_path, s_fails);
}

uint32_t connectTimeoutMs()
{
  return s_path == TbPath::Cellular ? kConnectTimeout2gMs : kConnectTimeoutMs;
}

bool startClient(Mode mode)
{
  clearEvents();
  esp_mqtt_client_config_t cfg = {};
  cfg.broker.address.hostname  = kHost;
  cfg.broker.address.port      = kPort;
#if CONFIG_INCUNEST_DC_TB_PLAIN_BENCH
  // Bench test only (finding PRB-109): plain MQTT, as the current firmware.
  cfg.broker.address.transport = MQTT_TRANSPORT_OVER_TCP;
#else
  cfg.broker.address.transport = MQTT_TRANSPORT_OVER_SSL;
  // The certificate of the server is checked against the ESP-IDF bundle,
  // and its name against the host: never an unchecked TLS session.
  cfg.broker.verification.crt_bundle_attach = esp_crt_bundle_attach;
#endif
  cfg.credentials.username = (mode == Mode::Provision) ? kTbProvisionUser : s_token;
  const bool cellular      = s_path == TbPath::Cellular;
  cfg.session.keepalive    = cellular ? kKeepalive2gS : kKeepaliveS;
  // The client task decides when to try again (tbRetryMs), for both modes.
  cfg.network.disable_auto_reconnect = true;
  cfg.network.timeout_ms             = cellular ? 30000 : 10000;
  cfg.buffer.size                    = 1024;
  cfg.buffer.out_size                = static_cast<int>(kMsgMax) + 64;
  cfg.task.stack_size                = 6144;
  s_client = esp_mqtt_client_init(&cfg);
  if (s_client == nullptr) {
    ESP_LOGW(TAG, "no MQTT client (memory)");
    return false;
  }
  esp_mqtt_client_register_event(s_client, MQTT_EVENT_ANY, onMqttEvent, nullptr);
  if (esp_mqtt_client_start(s_client) != ESP_OK) {
    esp_mqtt_client_destroy(s_client);
    s_client = nullptr;
    ESP_LOGW(TAG, "MQTT client did not start");
    return false;
  }
  s_mode       = mode;
  s_started_ms = nowMs();
  s_open       = false;
  s_requested  = false;
  return true;
}

struct Events {
  bool connected;
  bool disconnected;
  bool refused;
  int refusal_code;
  bool answer;
};

Events takeEvents(char *answer, size_t answer_len)
{
  Events ev = {};
  portENTER_CRITICAL(&s_ev_mux);
  ev.connected      = s_ev_connected;
  ev.disconnected   = s_ev_disconnected;
  ev.refused        = s_ev_refused;
  ev.refusal_code   = s_ev_refusal_code;
  ev.answer         = s_ev_answer;
  if (s_ev_answer && answer != nullptr && answer_len > 0) {
    strncpy(answer, s_ev_answer_buf, answer_len - 1);
    answer[answer_len - 1] = '\0';
  }
  s_ev_connected    = false;
  s_ev_disconnected = false;
  s_ev_refused      = false;
  s_ev_answer       = false;
  memset(s_ev_answer_buf, 0, sizeof(s_ev_answer_buf));
  portEXIT_CRITICAL(&s_ev_mux);
  return ev;
}

bool publish(const char *topic, const char *json, size_t len)
{
  // QoS 0: handed to the TLS connection or refused, as PubSubClient in the
  // current firmware. >= 0 is a message id; < 0 an error.
  return s_client != nullptr && esp_mqtt_client_publish(s_client, topic, json, static_cast<int>(len), 0, 0) >= 0;
}

// ---- Provisioning ----------------------------------------------------------

void provisionStep(uint32_t now)
{
  static char answer[kAnswerMax + 1];
  setState(TbClientState::Provisioning);

  if (s_mode == Mode::None) {
    if (static_cast<int32_t>(now - s_next_try_ms) < 0 || !s_policy.due(now)) {
      return;
    }
    if (!startClient(Mode::Provision)) {
      retryLater(now);
    }
    return;
  }

  const Events ev = takeEvents(answer, sizeof(answer));
  if (ev.connected) {
    s_open = true;
    char name[40];
    char request[256];
    const size_t name_len = tbDeviceName(s_serial, s_policy.retry(), name, sizeof(name));
    const size_t req_len  = (name_len > 0) ? tbProvisionRequest(name, kProvisionKey, kProvisionSecret,
                                                                request, sizeof(request))
                                           : 0;
    const bool ok = req_len > 0 &&
                    esp_mqtt_client_subscribe_single(s_client, kTbProvisionResponseTopic, 0) >= 0 &&
                    publish(kTbProvisionRequestTopic, request, req_len);
    memset(request, 0, sizeof(request)); // it carries the secret
    if (ok) {
      s_requested = true;
      s_policy.sent(now);
      withStatus([](TbClientStatus &s) { s.provision_requests++; });
      // The device name is not a secret; the key and the secret are never logged.
      ESP_LOGI(TAG, "provisioning request sent as %s", name);
    } else {
      ESP_LOGW(TAG, "provisioning request not sent");
      stopClient();
      retryLater(now);
    }
    return;
  }
  if (ev.answer) {
    char token[kTbTokenMax + 1];
    const TbProvisionAnswer a = tbParseProvisionResponse(answer, token);
    memset(answer, 0, sizeof(answer));
    s_policy.answer(a);
    stopClient();
    if (a == TbProvisionAnswer::Token) {
      if (storeToken(token)) {
        strncpy(s_token, token, sizeof(s_token) - 1);
        s_has_token = true;
        withStatus([](TbClientStatus &s) { s.has_token = true; });
        ESP_LOGI(TAG, "registered in ThingsBoard: token stored in NVS");
      } else {
        ESP_LOGE(TAG, "registered, but the token could not be stored in NVS");
      }
    } else {
      ESP_LOGW(TAG, "provisioning answer: %s", tbProvisionAnswerName(a));
    }
    memset(token, 0, sizeof(token));
    withStatus([](TbClientStatus &s) { s.provision_retry = s_policy.retry(); });
    // With a token, the session starts at once; otherwise the next try waits.
    if (s_has_token) {
      s_fails       = 0;
      s_next_try_ms = now;
    } else {
      retryLater(now);
    }
    return;
  }
  // No answer in time to a request that went out, or a connection that never
  // opened. Before the request, due() is true by design: it is not a timeout.
  const bool no_answer  = s_requested && s_policy.due(now);
  const bool never_open = !s_open && static_cast<uint32_t>(now - s_started_ms) >= connectTimeoutMs();
  if (ev.refused || ev.disconnected || no_answer || never_open) {
    // Refused, dropped, or nothing in time: a new connection later.
    if (ev.refused) {
      withStatus([&](TbClientStatus &s) {
        s.refused++;
        s.last_refusal_code = ev.refusal_code;
      });
    }
    ESP_LOGW(TAG, "provisioning connection %s", ev.refused ? "refused" : "lost or no answer");
    stopClient();
    retryLater(now);
  }
}

// ---- Session with the token ------------------------------------------------

TbPeriodicInput gather()
{
  // Static: big structures, read by this task only.
  static SensorsSnapshot s;
  static ActuatorsStatus a;
  static HmiLinkStatus h;
  s                    = sensorsSnapshot();
  a                    = actuatorsStatus();
  h                    = CommunicationHost_Status();
  const AlarmsStatus al = alarmsStatus();

  TbPeriodicInput in = {};
  in.skin_c          = s.skin_valid ? s.skin_c : NAN;
  in.air_c           = s.air_valid ? s.air_c : NAN;
  in.humidity_pct    = (s.air_valid && s.humidity_ok_ms != 0) ? s.humidity_pct : NAN;
  in.air_redundant_c = (s.air_redundant_ok_ms != 0) ? s.air_redundant_c : NAN;
  in.ambient_c       = (s.ambient_ok_ms != 0) ? s.ambient_c : NAN;
  in.ambient_rh_pct  = (s.ambient_ok_ms != 0) ? s.ambient_rh_pct : NAN;
  const bool sys     = s.system_monitor_present && s.system_samples > 0;
  in.system_a        = sys ? s.system_a : NAN;
  in.system_v        = sys ? s.system_v : NAN;
  float v5_v = NAN;
  float v5_a = NAN;
  if (!boardReadRail(Rail::Usb, &v5_v, &v5_a)) {
    v5_v = NAN;
    v5_a = NAN;
  }
  in.v5_a = v5_a;
  in.v5_v = v5_v;

  in.temperature_control   = h.temperature_control;
  in.humidity_control      = h.humidity_control;
  in.phototherapy          = h.phototherapy_requested;
  in.skin_mode             = h.control_mode == CONTROL_SKIN_MODE;
  in.desired_temperature_c = h.desired_temperature;
  in.desired_humidity_pct  = h.desired_humidity;

  in.fan_a         = (s.fan_samples > 0) ? s.fan_a : NAN;
  in.heater_a      = (s.heater_samples > 0) ? s.heater_a : NAN;
  in.lamp_a        = (s.lamp_samples > 0) ? s.lamp_a : NAN;
  in.fan_commanded = a.fan.commanded;
  in.fan_rpm       = a.fan_rpm;
  in.fan_pwm       = static_cast<int>(a.ctl_written);

  in.standby_h    = h.usage_h[USAGE_STANDBY];
  in.control_h    = h.usage_h[USAGE_CONTROL];
  in.heater_h     = h.usage_h[USAGE_HEATER];
  in.fan_h        = h.usage_h[USAGE_FAN];
  in.humidifier_h = h.usage_h[USAGE_HUMIDIFIER];
  in.photo_h      = h.usage_h[USAGE_PHOTO];

  in.alarms = al.bitmask;

  in.cellular = s_path == TbPath::Cellular;
  in.csq      = in.cellular ? modemManagerStatus().csq : -1;
  return in;
}

void sendConfig()
{
  static SensorsSnapshot s;
  static ActuatorsStatus a;
  static HmiLinkStatus h;
  s = sensorsSnapshot();
  a = actuatorsStatus();
  h = CommunicationHost_Status();
  char fw[24];
  snprintf(fw, sizeof(fw), "DC-%.15s", esp_app_get_description()->version);

  TbConfigInput in   = {};
  in.serial           = s_serial;
  in.reset_reason     = static_cast<int>(esp_reset_reason());
  in.hw_num           = kHwNum;
  in.hw_revision      = kHwRevision;
  in.fw_version       = fw;
  in.free_heap        = esp_get_free_heap_size();
  in.min_free_heap    = esp_get_minimum_free_heap_size();
  in.uptime_s         = static_cast<uint32_t>(esp_timer_get_time() / 1000000);
  in.hmi_boot_count   = h.display_boots;
  in.hmi_last_reset   = h.display_last_reset;
  in.language         = h.language;
  in.calibrated       = s.skin_calibrated;
  in.fan_has_feedback = a.fan_setup.has_feedback;
  in.cellular         = s_path == TbPath::Cellular;
  static ModemManagerStatus modem;
  static char iccid[24];
  if (in.cellular) {
    modem   = modemManagerStatus();
    in.ccid = simIccidFrom(modem.ccid, iccid, sizeof(iccid)) ? iccid : nullptr;
    in.imei = modem.imei;
    in.apn  = modem.apn;
    in.oper = modem.oper;
    in.modem_power_cycles = modem.tries > 0 ? modem.tries - 1 : 0;
  }
  const size_t n = tbBuildConfig(in, s_msg, sizeof(s_msg));
  if (n > 0 && publish(kTbTelemetryTopic, s_msg, n)) {
    s_schedule.configSent();
    withStatus([](TbClientStatus &st) { st.config_sent++; });
  }
}

// The report of a crash in the last run, with QoS 1: it is dropped (and its
// core dump erased) only when the server confirms it. A connection that ends
// first sends it again on the next one.
void sendCrashReport()
{
  if (!crashReportPending()) {
    return;
  }
  bool acked = false;
  portENTER_CRITICAL(&s_ev_mux);
  if (s_crash_msg_id >= 0 && s_ev_acked_msg_id == s_crash_msg_id) {
    acked             = true;
    s_crash_msg_id    = -1;
    s_ev_acked_msg_id = -1;
  }
  const bool waiting = s_crash_msg_id >= 0;
  portEXIT_CRITICAL(&s_ev_mux);
  if (acked) {
    crashReportSent();
    return;
  }
  if (waiting || s_client == nullptr) {
    return;
  }
  const size_t n = crashReportJson(s_msg, sizeof(s_msg));
  const int id   = (n > 0) ? esp_mqtt_client_publish(s_client, kTbTelemetryTopic, s_msg, static_cast<int>(n), 1, 0) : -1;
  if (id > 0) {
    portENTER_CRITICAL(&s_ev_mux);
    s_crash_msg_id = id; // a PUBACK already recorded with this id counts
    portEXIT_CRITICAL(&s_ev_mux);
  }
}

// The result of the last hardware test (E1.5), once. QoS 0 as the rest of
// the telemetry: a message lost on the way is not sent again.
void sendHwTestReport()
{
  uint32_t seq   = 0;
  const size_t n = hwTestReportJson(s_msg, sizeof(s_msg), &seq);
  if (n > 0 && publish(kTbTelemetryTopic, s_msg, n)) {
    hwTestReportSent(seq);
    ESP_LOGI(TAG, "hardware test result sent");
  }
}

void sendTelemetry(uint32_t now)
{
  const TbPeriodicInput in = gather();
  TbTelemetryState next;
  const size_t n = tbBuildTelemetry(in, s_tel_state, &next, s_msg, sizeof(s_msg));
  if (n == 0) {
    withStatus([](TbClientStatus &st) { st.telemetry_too_long++; });
    ESP_LOGE(TAG, "telemetry message does not fit in %u bytes", static_cast<unsigned>(sizeof(s_msg)));
  } else if (publish(kTbTelemetryTopic, s_msg, n)) {
    s_tel_state = next;
    therapy_off_edge_published(&s_off_edge, now);
    withStatus([&](TbClientStatus &st) {
      st.telemetry_sent++;
      st.telemetry_sent_2g += in.cellular ? 1 : 0;
    });
  } else {
    withStatus([](TbClientStatus &st) { st.telemetry_failed++; });
  }
  s_schedule.telemetryTried(now);
}

// ---- Server-side RPC -------------------------------------------------------

void answerRpc(const char *id, const char *status, const char *reason)
{
  char topic[48];
  char body[96];
  const size_t t = tbRpcResponseTopic(id, topic, sizeof(topic));
  const size_t n = tbRpcAnswer(status, reason, body, sizeof(body));
  if (t > 0 && n > 0 && publish(topic, body, n)) {
    withStatus([](TbClientStatus &s) { s.rpc_answered++; });
  }
}

void handleRpc()
{
  static RpcRequest req;
  static TbRpcWifi wifi;
  while (xQueueReceive(s_rpc_queue, &req, 0) == pdTRUE) {
    char method[24];
    const TbRpcMethod m = tbParseRpc(req.payload, &wifi, method, sizeof(method));
    switch (m) {
      case TbRpcMethod::Restart: {
        const RemoteRestartVerdict v = remoteRestartRequest("ThingsBoard");
        if (v == REMOTE_RESTART_OK) {
          answerRpc(req.id, "restarting", nullptr);
        } else {
          answerRpc(req.id, "refused", remote_restart_reason(v));
        }
        break;
      }
      case TbRpcMethod::SetWifi:
        // The credentials are never logged.
        if (wifi.valid && wifiManagerSetCredentials(wifi.ssid, wifi.password)) {
          ESP_LOGI(TAG, "RPC setWifi: credentials applied");
          answerRpc(req.id, "ok", nullptr);
        } else {
          ESP_LOGW(TAG, "RPC setWifi: invalid ssid or password");
          answerRpc(req.id, "invalid", nullptr);
        }
        break;
      case TbRpcMethod::CheckOta:
        tbOtaCheckNow();
        answerRpc(req.id, "checking", nullptr);
        break;
      case TbRpcMethod::CapturePpg: {
        // The answers of the current firmware (rpc_capture_ppg_cb).
        const PpgCapture r = ppgSnapshotRequest(esp_log_timestamp());
        answerRpc(req.id,
                  r == PpgCapture::Started ? "started" : (r == PpgCapture::Busy ? "busy" : "signal_not_ready"),
                  nullptr);
        break;
      }
      case TbRpcMethod::Unknown:
        // An answer spares the dashboard a timeout.
        ESP_LOGW(TAG, "RPC %s: not in this firmware", method);
        answerRpc(req.id, "unsupported", nullptr);
        break;
      case TbRpcMethod::Invalid:
        ESP_LOGW(TAG, "RPC request without a method");
        answerRpc(req.id, "invalid", nullptr);
        break;
    }
    memset(&wifi, 0, sizeof(wifi));
    memset(&req, 0, sizeof(req));
  }
}

void sessionStep(uint32_t now)
{
  if (s_mode == Mode::None) {
    setState(TbClientState::Connecting);
    if (static_cast<int32_t>(now - s_next_try_ms) < 0) {
      return;
    }
    if (!startClient(Mode::Session)) {
      retryLater(now);
    }
    return;
  }

  const Events ev = takeEvents(nullptr, 0);
  if (ev.connected) {
    s_open           = true;
    s_refusal_logged = false;
    s_schedule.connected();
    setState(TbClientState::Connected);
    s_connected_ms = now;
    const uint32_t open_ms = now - s_started_ms;
    withStatus([&](TbClientStatus &s) {
      s.connects++;
      s.connects_2g += s_path == TbPath::Cellular ? 1 : 0;
      s.open_ms = open_ms;
    });
    ESP_LOGI(TAG, "connected to ThingsBoard over %s (%s) in %u ms", tbPathName(s_path), kTransportName,
             static_cast<unsigned>(open_ms));
    // esp-mqtt does not keep subscriptions across connections: on each one.
    if (esp_mqtt_client_subscribe_single(s_client, kTbRpcRequestTopicFilter, 0) < 0) {
      ESP_LOGW(TAG, "no subscription to the RPC requests");
    }
    tbOtaConnected(s_client);
  }
  const bool never_open = !s_open && static_cast<uint32_t>(now - s_started_ms) >= connectTimeoutMs();
  if (ev.refused || ev.disconnected || never_open) {
    if (ev.refused) {
      withStatus([&](TbClientStatus &s) {
        s.refused++;
        s.last_refusal_code = ev.refusal_code;
      });
      // A refused token is reported once per run of refusals, not every
      // 30 s. The token is kept: erasing it would make the unit register
      // again under a new name. Left for a decision (README).
      if (!s_refusal_logged) {
        ESP_LOGW(TAG, "the broker refused the connection (code %d)", ev.refusal_code);
        s_refusal_logged = true;
      }
    } else {
      ESP_LOGW(TAG, "connection with ThingsBoard lost");
    }
    // A session that lasted starts the count of failures again; one that the
    // broker drops at once does not, or the waits over the 2G never grow.
    if (s_open && static_cast<uint32_t>(now - s_connected_ms) >= kStableMs) {
      s_fails = 0;
    }
    stopClient();
    setState(TbClientState::Connecting);
    retryLater(now);
    return;
  }
  if (tbClientStatus().state != TbClientState::Connected) {
    return;
  }
  handleRpc();
  const bool cellular = s_path == TbPath::Cellular;
  static HmiLinkStatus ordered; // big: off the stack
  ordered = CommunicationHost_Status();
  tbOtaStep(s_client, now, !cellular,
            ordered.temperature_control || ordered.humidity_control ||
                ordered.phototherapy_requested);
  ppgSnapshotStep(s_client, now, !cellular);
  if (s_schedule.configDue()) {
    sendConfig();
  }
  sendCrashReport();
  sendHwTestReport();
  // Over the 2G the next message may be an hour away: a therapy switched off
  // is told at once, as in the current firmware.
  static HmiLinkStatus h; // big: off the stack, as in gather()
  h = CommunicationHost_Status();
  const DeviceSettings &set = storedSettings();
  const uint32_t period = tbPeriodMs(s_path, h.temperature_control || h.humidity_control,
                                     h.phototherapy_requested,
                                     {set.actuatingPeriod, set.phototherapyPeriod, set.standbyPeriod});
  // Not before the gap from the last try either: one that failed is not repeated on every turn.
  const bool off_due = cellular && therapy_off_edge_due(&s_off_edge, now) &&
                       s_schedule.telemetryDue(now, THERAPY_OFF_EDGE_MIN_GAP_MS);
  if (s_schedule.telemetryDue(now, period) || off_due) {
    sendTelemetry(now);
  }
}

void tbTask(void *)
{
  loadToken();
  therapy_off_edge_init(&s_off_edge);
  uint32_t wifi_seen_ms = nowMs(); // counted from the start until the WiFi first comes up
  bool wifi_gone        = false;   // out for kTbWifiGoneMs: kept, or it would wrap after 49 days
  TbPath last_used      = TbPath::None;
  withStatus([](TbClientStatus &s) {
    s.has_token        = s_has_token;
    s.secrets_built_in = kSecrets;
  });
  ESP_LOGI(TAG, "ThingsBoard client on port %u, %s, provisioning secrets %s",
           static_cast<unsigned>(kPort), s_has_token ? "token stored" : "no token",
           kSecrets ? "built in" : "not built in");
#if CONFIG_INCUNEST_DC_TB_PLAIN_BENCH
  ESP_LOGW(TAG, "PLAIN MQTT WITHOUT TLS: bench test only (PRB-109), never for a unit in use");
#endif

  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(kLoopMs));
    const uint32_t now = nowMs();
    withStatus([](TbClientStatus &s) {
      s.stack_free = static_cast<int>(uxTaskGetStackHighWaterMark(nullptr));
    });

    {
      static HmiLinkStatus h; // big: off the stack, as in gather()
      h = CommunicationHost_Status();
      therapy_off_edge_observe(&s_off_edge, h.phototherapy_requested, h.temperature_control || h.humidity_control);
    }

    const bool wifi_up = wifiManagerStatus().up;
    if (wifi_up) {
      wifi_seen_ms = now;
      wifi_gone    = false;
    } else if (now - wifi_seen_ms >= kTbWifiGoneMs) {
      wifi_gone = true;
    }
    const TbPath path = tbChoosePath(wifi_up, wifi_gone ? kTbWifiGoneMs : now - wifi_seen_ms, modemManagerStatus().ppp_up);
    if (path != s_path) {
      // The connection belongs to the network it was opened on: a new one.
      ESP_LOGI(TAG, "network for ThingsBoard: %s -> %s", tbPathName(s_path), tbPathName(path));
      if (s_mode != Mode::None) {
        stopClient();
      }
      s_path = path;
      // A 2G link that comes and goes keeps its wait: every new try costs
      // mobile data. The WiFi starts afresh.
      if (path != TbPath::None) {
        if (path != TbPath::Cellular || last_used != TbPath::Cellular) {
          s_fails       = 0;
          s_next_try_ms = now;
        }
        last_used = path;
      }
      withStatus([&](TbClientStatus &s) { s.path = path; });
    }
    if (path == TbPath::None) {
      if (static_cast<int32_t>(now - s_next_try_ms) > 0) {
        s_next_try_ms = now; // a wait that is over stays over, however long this lasts
      }
      setState(TbClientState::WaitNetwork);
      continue;
    }
    if (s_has_token) {
      if (s_mode == Mode::Provision) {
        stopClient();
      }
      sessionStep(now);
      continue;
    }
    if (s_serial == 0) {
      setState(TbClientState::NoSerial);
      continue;
    }
    if (!kSecrets) {
      setState(TbClientState::NoSecrets);
      continue;
    }
    if (s_policy.exhausted()) {
      setState(TbClientState::Exhausted);
      continue;
    }
    provisionStep(now);
  }
}

} // namespace

const char *tbClientStateName(TbClientState s)
{
  switch (s) {
    case TbClientState::Off:          return "off";
    case TbClientState::NoSerial:     return "no_serial";
    case TbClientState::NoSecrets:    return "no_secrets";
    case TbClientState::WaitNetwork:  return "wait_network";
    case TbClientState::Provisioning: return "provisioning";
    case TbClientState::Exhausted:    return "exhausted";
    case TbClientState::Connecting:   return "connecting";
    case TbClientState::Connected:    return "connected";
  }
  return "?";
}

void tbClientStart(int32_t serial_number)
{
  if (!kEnabled) {
    ESP_LOGI(TAG, "ThingsBoard client not built in (CONFIG_INCUNEST_DC_TB)");
    return;
  }
  if (kHost == nullptr || kHost[0] == '\0') {
    ESP_LOGW(TAG, "ThingsBoard client not started: no DC_TB_HOST in Credentials.h");
    return;
  }
  s_serial    = serial_number;
  s_rpc_queue = xQueueCreate(kRpcQueueLen, sizeof(RpcRequest));
  if (s_rpc_queue == nullptr) {
    ESP_LOGE(TAG, "no memory for the RPC queue");
    return;
  }
  if (!tbOtaInit()) {
    ESP_LOGE(TAG, "no memory for the update queue");
    return;
  }
  if (xTaskCreate(tbTask, "tb", kTaskStack, nullptr, 3, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "no memory for the ThingsBoard task");
  }
}

TbClientStatus tbClientStatus(void)
{
  TbClientStatus copy;
  portENTER_CRITICAL(&s_st_mux);
  copy = s_status;
  portEXIT_CRITICAL(&s_st_mux);
  return copy;
}
