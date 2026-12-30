#include "system/hw_test.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <ctime>

#include "esp_heap_caps.h"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "hw_test_judge.h"
#include "modules/actuators/actuators_module.h"
#include "modules/alarms/alarms_module.h"
#include "modules/sensors/sensors_module.h"
#include "modules/spo2/spo2_module.h"
#include "nvs.h"
#include "protocol/CommTask.h"
#include "sim_activation.h"
#include "system/modem_manager.h"
#include "system/sim_activator.h"
#include "system/system_clock.h"
#include "system/tb_client.h"
#include "system/wifi_manager.h"

namespace {

const char *const TAG = "HWTEST";

constexpr uint32_t kStepMs          = 100;
constexpr uint32_t kFanTestMaxMs    = 30000;
// 8 kB: the SIM step makes a TLS handshake on this task (the current
// firmware gives its own task 8 kB for it). Only while a test runs.
constexpr uint32_t kStackBytes      = 8192;
constexpr const char *kAllOff       = "heat=off lamp=off hum=off fan=auto";

// The steps in the order the current firmware runs them: those that switch
// nothing on first, then the others one after another.
constexpr uint8_t kPassive[] = {
    FTEST_MB_SYSINFO,   FTEST_MB_INA3221,  FTEST_MB_CHARGER, FTEST_MB_POWER_SRC, FTEST_MB_SKIN_ADC,
    FTEST_MB_ENV_SENSOR, FTEST_MB_SB_STATUS, FTEST_MB_SB_DOOR, FTEST_MB_SB_CAMERA, FTEST_MB_AFE_PROBE,
    FTEST_MB_HMI_LINK,  FTEST_MB_GSM_AT,   FTEST_MB_GSM_SIM, FTEST_MB_SIM_ACT,   FTEST_MB_GSM_SIGNAL,
    FTEST_MB_GSM_NET,   FTEST_MB_WIFI,     FTEST_MB_TB_PROVISION, FTEST_MB_TIME, FTEST_MB_NVS,
    FTEST_MB_LITTLEFS,
};
constexpr uint8_t kActive[] = {
    FTEST_MB_STANDBY,  FTEST_MB_ACTUATORS, FTEST_MB_FAN_RPM, FTEST_MB_HUMID_USB,
    FTEST_MB_BUZZER,   FTEST_MB_AFE_SPI,   FTEST_MB_SB_ENV,  FTEST_MB_SB_LIGHT,
};

char s_fw[24]                   = "DC";
QueueHandle_t s_lines           = nullptr;
std::atomic<bool> s_running{false};
std::atomic<bool> s_abort{false};
std::atomic<int> s_confirm{-1}; // -1 none, 0 no, 1 yes
std::atomic<unsigned> s_confirm_id{FTEST_ID_NONE};
unsigned s_only = FTEST_ID_NONE; // RUN,<id>; FTEST_ID_NONE: the whole battery
uint32_t s_started_ms = 0;
// Internal memory free when the test was asked for, before its own task took
// its stack out of it: what the step SYSINFO judges (finding PRB-146).
uint32_t s_heap_at_start = 0;
const char *s_stop_reason = nullptr;

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
uint8_t s_last[FTEST_MB_COUNT]; // last state of each step, FTEST_ID_NONE never run
uint32_t s_runs  = 0;
HwTally s_tally;
// The result of the last whole run for ThingsBoard (decision 4 of E1.5):
// built at its end, sent once by tb_client. Kept in RAM only: a restart
// before the board reaches the server loses it (the test is run again).
char s_report[340];
uint32_t s_report_seq = 0; // goes up with every whole run
uint32_t s_sent_seq   = 0; // the last one the server took
FanTestReport s_fan; // of the last fan step, for FAN_RPM
bool s_fan_ran = false;

void push(const char *line)
{
  if (s_lines == nullptr || xQueueSend(s_lines, line, pdMS_TO_TICKS(200)) != pdTRUE) {
    ESP_LOGW(TAG, "line for the display lost: %.20s", line);
  }
}

void emit(unsigned id, FtestStatus st, const char *detail)
{
  char line[FTEST_TX_LINE_MAX];
  if (ftest_format_result(line, sizeof(line), id, st, detail) > 0) {
    push(line);
  }
  if (st != FTEST_RUNNING && st != FTEST_CONFIRM && st != FTEST_WAIT) {
    portENTER_CRITICAL(&s_mux);
    s_last[id] = static_cast<uint8_t>(st);
    s_tally.add(st);
    portEXIT_CRITICAL(&s_mux);
    ESP_LOGI(TAG, "%s: %s %s", ftest_id_key(id),
             st == FTEST_PASS ? "PASS" : st == FTEST_FAIL ? "FAIL" : st == FTEST_WARN ? "WARN" : "SKIP",
             detail != nullptr ? detail : "");
  }
}

void emit(unsigned id, const HwJudgement &j) { emit(id, j.status, j.detail); }

// Why the test must end now, or nullptr.
const char *mustStop()
{
  if (s_abort.load()) {
    return "aborted";
  }
  const HmiLinkStatus link = CommunicationHost_Status();
  if (!link.alive) {
    return "hmi lost";
  }
  if (actuatorsStatus().unit_orders_fan) {
    return "control on";
  }
  if (esp_log_timestamp() - s_started_ms > kHwBatteryMaxMs) {
    return "timeout";
  }
  return nullptr;
}

// Waits, false if the test must end.
bool waitMs(uint32_t ms)
{
  const uint32_t until = esp_log_timestamp() + ms;
  while (static_cast<int32_t>(esp_log_timestamp() - until) < 0) {
    if ((s_stop_reason = mustStop()) != nullptr) {
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(kStepMs));
  }
  return (s_stop_reason = mustStop()) == nullptr;
}

bool fresh(uint32_t ok_ms) { return ok_ms != 0 && esp_log_timestamp() - ok_ms <= kHwFreshMs; }

void order(const char *text)
{
  if (!actuatorsBenchCommand(text)) {
    ESP_LOGE(TAG, "order not taken: %s", text);
  }
}

// ---- steps that switch nothing on -------------------------------------------

// GSM_AT, GSM_SIM, GSM_SIGNAL and GSM_NET, from the state of the modem task.
HwModemView modemView()
{
  const ModemManagerStatus m = modemManagerStatus();
  HwModemView v              = {};
  v.enabled                  = m.enabled && !m.crash_hold;
  v.answered                 = m.answered;
  v.sim_ready                = m.sim_ready;
  v.pin                      = m.sim_pin;
  v.csq                      = m.csq;
  v.reg                      = m.reg_stat;
  v.ppp                      = m.ppp_up;
  v.wifi_up                  = wifiManagerStatus().up;
  return v;
}

// Asks the judge again every 200 ms until it decides. The time counts from
// the start of this step: the steps run one after another here (the SIM
// activation alone may take 80 s), so a clock started with the battery would
// leave the later steps no time at all.
template <typename Judge>
HwJudgement waitForGsm(Judge judge)
{
  const uint32_t t0 = esp_log_timestamp();
  for (;;) {
    const HwJudgement j = judge(modemView(), esp_log_timestamp() - t0);
    if (j.status != FTEST_RUNNING) {
      return j;
    }
    if (!waitMs(200)) {
      return hwMake(FTEST_SKIP, s_stop_reason);
    }
  }
}

bool gsmSimOk()
{
  // In the whole battery GSM_SIM was judged just before; run alone, judge it now.
  if (s_only == FTEST_ID_NONE && s_last[FTEST_MB_GSM_SIM] != FTEST_ID_NONE) {
    return s_last[FTEST_MB_GSM_SIM] == FTEST_PASS;
  }
  return waitForGsm([](const HwModemView &v, uint32_t t) { return hwJudgeGsmSim(v, t); }).status == FTEST_PASS;
}

HwJudgement gsmStep(unsigned id)
{
  // A modem off and waiting for its next try is woken: the test is now.
  if (id == FTEST_MB_GSM_AT || (id == FTEST_MB_GSM_SIM && !modemManagerStatus().sim_ready)) {
    modemManagerRetryNow();
  }
  switch (id) {
  case FTEST_MB_GSM_AT:
    return waitForGsm([](const HwModemView &v, uint32_t t) { return hwJudgeGsmAt(v, t); });
  case FTEST_MB_GSM_SIM:
    return waitForGsm([](const HwModemView &v, uint32_t t) { return hwJudgeGsmSim(v, t); });
  case FTEST_MB_GSM_SIGNAL: {
    const bool sim_ok = gsmSimOk();
    return waitForGsm([sim_ok](const HwModemView &v, uint32_t t) { return hwJudgeGsmSignal(v, t, sim_ok); });
  }
  default: {
    const bool sim_ok = gsmSimOk();
    return waitForGsm([sim_ok](const HwModemView &v, uint32_t t) { return hwJudgeGsmNet(v, t, sim_ok); });
  }
  }
}

// SIM_ACT: activates the unit's Onomondo SIM through the Onomondo API, over
// the WiFi (sim_activation.h). It waits for the ICCID and the WiFi, then asks
// and, only if the SIM is inactive, activates it. Up to 80 s, as in the
// current firmware.
HwJudgement simActStep()
{
  if (!modemManagerStatus().enabled) {
    return hwMake(FTEST_SKIP, "2G off");
  }
  if (!gsmSimOk()) {
    return hwMake(FTEST_SKIP, "no sim");
  }
  char key[kSimKeyMax + 1];
  if (!simKeyRead(key, sizeof(key))) {
    return hwMake(FTEST_WARN, "no key");
  }
  const uint32_t t0 = esp_log_timestamp();
  char iccid[kSimIccidMax + 1];
  if (!simIccidFrom(modemManagerStatus().ccid, iccid, sizeof(iccid))) {
    modemManagerRetryNow(); // the modem may be off, waiting: the ICCID comes with the SIM
  }
  bool have_iccid = false;
  bool have_wifi  = false;
  while (esp_log_timestamp() - t0 < kSimStepBudgetMs) {
    have_iccid = simIccidFrom(modemManagerStatus().ccid, iccid, sizeof(iccid));
    have_wifi  = wifiManagerStatus().up;
    if ((have_iccid && have_wifi) || (have_iccid && !simIccidIsOnomondo(iccid))) {
      break;
    }
    if (!waitMs(500)) {
      simWipe(key, sizeof(key));
      return hwMake(FTEST_SKIP, s_stop_reason);
    }
  }
  if (!have_iccid) {
    simWipe(key, sizeof(key));
    return hwMake(FTEST_WARN, "no iccid");
  }
  if (!simIccidIsOnomondo(iccid)) {
    simWipe(key, sizeof(key));
    return hwMake(FTEST_SKIP, "not onomondo");
  }
  if (!have_wifi) {
    simWipe(key, sizeof(key));
    return hwMake(FTEST_WARN, "no wifi");
  }

  static char resp[768];
  SimAct act;
  simActBegin(&act, esp_log_timestamp());
  while (act.result == SimActResult::Running) {
    if (esp_log_timestamp() - t0 >= kSimStepBudgetMs) {
      act.result = SimActResult::Unreachable;
      snprintf(act.detail, sizeof(act.detail), "timeout");
      break;
    }
    const SimActRequest due = simActDue(&act, esp_log_timestamp());
    if (due == SimActRequest::None) {
      if (!waitMs(100)) {
        simWipe(key, sizeof(key));
        return hwMake(FTEST_SKIP, s_stop_reason);
      }
      continue;
    }
    int status = 0;
    if (due == SimActRequest::Get) {
      simApiRequest("GET", iccid, key, nullptr, &status, resp, sizeof(resp));
    } else {
      simApiRequest("PATCH", iccid, key, "{\"activated\":true}", &status, resp, sizeof(resp));
    }
    ESP_LOGI(TAG, "sim_act: %s -> %d", due == SimActRequest::Get ? "GET" : "PATCH", status);
    simActAnswer(&act, esp_log_timestamp(), status, resp);
  }
  simWipe(key, sizeof(key));
  ESP_LOGW(TAG, "sim_act iccid=%s result=%s (%s) after %u requests, stack never used %u B", iccid,
           simActResultName(act.result), act.detail, static_cast<unsigned>(act.requests),
           static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
  switch (act.result) {
  case SimActResult::Activated:
    modemManagerRetryNow(); // the network may take the SIM now
    return hwMake(FTEST_PASS, act.detail);
  case SimActResult::AlreadyActive:
    return hwMake(FTEST_PASS, act.detail);
  case SimActResult::Error:
    return hwMake(FTEST_FAIL, act.detail);
  default:
    return hwMake(FTEST_WARN, act.detail);
  }
}

HwJudgement passive(unsigned id)
{
  const SensorsSnapshot s = sensorsSnapshot();
  switch (id) {
  case FTEST_MB_SYSINFO:
    return hwJudgeHeap(s_heap_at_start, s_fw);
  case FTEST_MB_INA3221:
    if (!s.system_monitor_present) {
      return hwMake(FTEST_FAIL, "system monitor");
    }
    if (!s.heater_monitor_present || s.heater_monitor_lost) {
      return hwMake(FTEST_FAIL, "heater monitor");
    }
    return hwMake(FTEST_PASS, "both answer");
  case FTEST_MB_CHARGER:
    return fresh(s.charger_ok_ms) ? hwMake(FTEST_PASS, "answers") : hwMake(FTEST_FAIL, "no answer");
  case FTEST_MB_SKIN_ADC:
    return hwJudgeSkin(fresh(s.skin_ok_ms), s.skin_valid, s.skin_c);
  case FTEST_MB_ENV_SENSOR: {
    if (!fresh(s.air_ok_ms) || !s.air_valid) {
      return hwMake(FTEST_FAIL, "no air reading");
    }
    char d[FTEST_DETAIL_MAX + 1];
    snprintf(d, sizeof(d), "%.1f C %.0f%%", static_cast<double>(s.air_c), static_cast<double>(s.humidity_pct));
    return hwMake(FTEST_PASS, d);
  }
  case FTEST_MB_AFE_PROBE:
    return spo2SignalValid() ? hwMake(FTEST_PASS, "signal") : hwMake(FTEST_WARN, "no finger/probe");
  case FTEST_MB_HMI_LINK:
    return CommunicationHost_Status().alive ? hwMake(FTEST_PASS, "alive") : hwMake(FTEST_FAIL, "silent");
  case FTEST_MB_WIFI: {
    const WifiManagerStatus w = wifiManagerStatus();
    if (!w.up) {
      return hwMake(FTEST_WARN, w.has_stored ? "not joined" : "no network set");
    }
    char d[FTEST_DETAIL_MAX + 1];
    snprintf(d, sizeof(d), "%d dBm", w.rssi);
    return hwMake(FTEST_PASS, d);
  }
  case FTEST_MB_TB_PROVISION: {
    const TbClientStatus t = tbClientStatus();
    if (!t.has_token) {
      return hwMake(FTEST_WARN, "not registered");
    }
    return hwMake(FTEST_PASS, tbClientStateName(t.state));
  }
  case FTEST_MB_TIME:
    return (systemClockSource() != PROTO_TIME_SOURCE_NONE) ? hwMake(FTEST_PASS, "set")
                                                          : hwMake(FTEST_WARN, "no time");
  case FTEST_MB_NVS: {
    nvs_stats_t st = {};
    if (nvs_get_stats(nullptr, &st) != ESP_OK) {
      return hwMake(FTEST_FAIL, "no stats");
    }
    char d[FTEST_DETAIL_MAX + 1];
    snprintf(d, sizeof(d), "%u/%u entries", static_cast<unsigned>(st.used_entries),
             static_cast<unsigned>(st.total_entries));
    return hwMake(st.free_entries > 0 ? FTEST_PASS : FTEST_FAIL, d);
  }
  case FTEST_MB_LITTLEFS: {
    size_t total = 0, used = 0;
    if (esp_littlefs_info("spiffs", &total, &used) != ESP_OK) {
      return hwMake(FTEST_FAIL, "not mounted");
    }
    char d[FTEST_DETAIL_MAX + 1];
    snprintf(d, sizeof(d), "%u/%u KB", static_cast<unsigned>(used / 1024u), static_cast<unsigned>(total / 1024u));
    return hwMake(FTEST_PASS, d);
  }
  case FTEST_MB_GSM_AT:
  case FTEST_MB_GSM_SIM:
  case FTEST_MB_GSM_SIGNAL:
  case FTEST_MB_GSM_NET:
    return gsmStep(id);
  case FTEST_MB_SIM_ACT:
    return simActStep();
  default: // SensorBoard by USB, power source: not in DC yet
    return hwMake(FTEST_SKIP, "not in DC");
  }
}

// ---- steps that switch something on ------------------------------------------

HwJudgement standby()
{
  if (!waitMs(500)) {
    return hwMake(FTEST_SKIP, s_stop_reason);
  }
  HwAverage avg;
  avg.start(sensorsSnapshot().system_samples);
  const uint32_t until = esp_log_timestamp() + kHwStandbyMs;
  while (static_cast<int32_t>(esp_log_timestamp() - until) < 0) {
    if ((s_stop_reason = mustStop()) != nullptr) {
      return hwMake(FTEST_SKIP, s_stop_reason);
    }
    const SensorsSnapshot s = sensorsSnapshot();
    avg.add(s.system_samples, s.system_a);
    vTaskDelay(pdMS_TO_TICKS(kStepMs));
  }
  return hwJudgeStandby(avg.any(), avg.mean());
}

// The fan by its start-up test (fan_selftest.h).
HwJudgement fanStep()
{
  s_fan_ran = false;
  if (actuatorsStatus().test_phase != FanTestPhase::Idle &&
      actuatorsStatus().test_phase != FanTestPhase::Done) {
    return hwMake(FTEST_FAIL, "fan test busy");
  }
  order("selftest");
  const uint32_t t0 = esp_log_timestamp();
  bool seen_running = false;
  for (;;) {
    if ((s_stop_reason = mustStop()) != nullptr) {
      return hwMake(FTEST_SKIP, s_stop_reason);
    }
    const ActuatorsStatus a = actuatorsStatus();
    const bool running      = a.test_phase != FanTestPhase::Idle && a.test_phase != FanTestPhase::Done;
    if (running) {
      seen_running = true;
    } else if (seen_running) {
      s_fan     = a.test;
      s_fan_ran = true;
      return hwJudgeFan(a.test);
    }
    if (esp_log_timestamp() - t0 > kFanTestMaxMs) {
      return hwMake(FTEST_FAIL, seen_running ? "fan test too long" : "fan test refused");
    }
    vTaskDelay(pdMS_TO_TICKS(kStepMs));
  }
}

// An order of the actuators held for `on_ms`; the current of `what` is
// averaged over its last `avg_ms`. `stopped`: the duty was not written all
// that time (alarm cut, current limit).
struct Held {
  bool have;
  float amps;
  bool stopped;
};

enum class Load { Heater, Lamp };

Held hold(Load load, uint32_t on_ms, uint32_t avg_ms)
{
  char text[40];
  if (load == Load::Heater) {
    snprintf(text, sizeof(text), "heat=%u for=%u", static_cast<unsigned>(kHwHeaterDuty),
             static_cast<unsigned>(on_ms / 1000u));
  } else {
    snprintf(text, sizeof(text), "lamp=%u for=%u", static_cast<unsigned>(kHwLampDuty),
             static_cast<unsigned>(on_ms / 1000u));
  }
  order(text);
  Held h = {};
  HwAverage avg;
  bool averaging       = false;
  const uint32_t t0    = esp_log_timestamp();
  const uint32_t avg_t = t0 + on_ms - avg_ms;
  while (esp_log_timestamp() - t0 < on_ms - kStepMs) {
    if ((s_stop_reason = mustStop()) != nullptr) {
      order(kAllOff);
      h.stopped = true;
      return h;
    }
    const SensorsSnapshot s = sensorsSnapshot();
    const ActuatorsStatus a = actuatorsStatus();
    const uint32_t seq      = (load == Load::Heater) ? s.heater_samples : s.lamp_samples;
    const float amps        = (load == Load::Heater) ? s.heater_a : s.lamp_a;
    const uint32_t written  = (load == Load::Heater) ? a.heater_written : a.lamp_written;
    const uint32_t wanted   = (load == Load::Heater) ? kHwHeaterDuty : kHwLampDuty;
    if (!averaging && static_cast<int32_t>(esp_log_timestamp() - avg_t) >= 0) {
      averaging = true;
      avg.start(seq);
    } else if (averaging) {
      if (written != wanted) {
        h.stopped = true;
      }
      avg.add(seq, amps);
    }
    vTaskDelay(pdMS_TO_TICKS(kStepMs));
  }
  order(load == Load::Heater ? "heat=off" : "lamp=off");
  h.have = avg.any();
  h.amps = avg.mean();
  return h;
}

void actuatorsStep()
{
  const HwJudgement fan = fanStep();
  if (fan.status == FTEST_SKIP) {
    emit(FTEST_MB_ACTUATORS, fan);
    return;
  }
  HwJudgement heater = hwMake(FTEST_SKIP, "heater: fan failed");
  HwJudgement lamp   = hwMake(FTEST_SKIP, "lamp: fan failed");
  if (fan.status == FTEST_PASS) {
    // Never heat without air: only after the fan passed.
    const Held h = hold(Load::Heater, kHwHeaterOnMs, kHwHeaterAvgMs);
    if (s_stop_reason != nullptr) {
      emit(FTEST_MB_ACTUATORS, FTEST_SKIP, s_stop_reason);
      return;
    }
    heater = hwJudgeHeater(h.have, h.amps, h.stopped);
    if (!waitMs(500)) {
      emit(FTEST_MB_ACTUATORS, FTEST_SKIP, s_stop_reason);
      return;
    }
    const Held l = hold(Load::Lamp, kHwLampOnMs, kHwLampAvgMs);
    if (s_stop_reason != nullptr) {
      emit(FTEST_MB_ACTUATORS, FTEST_SKIP, s_stop_reason);
      return;
    }
    lamp = hwJudgeLamp(l.have, l.amps, l.stopped);
  }
  emit(FTEST_MB_ACTUATORS, hwCombine(fan, heater, lamp));
}

HwJudgement humidifierStep()
{
  // The fan runs with the humidifier, so the baseline is taken with it on.
  order("fan=on for=10");
  if (!waitMs(2000)) {
    order(kAllOff);
    return hwMake(FTEST_SKIP, s_stop_reason);
  }
  HwAverage base;
  base.start(sensorsSnapshot().system_samples);
  const uint32_t b0 = esp_log_timestamp();
  while (esp_log_timestamp() - b0 < kHwHumBaseMs) {
    // An ABORT or a lost link here must not be followed by hum=on below.
    if ((s_stop_reason = mustStop()) != nullptr) {
      order(kAllOff);
      return hwMake(FTEST_SKIP, s_stop_reason);
    }
    const SensorsSnapshot s = sensorsSnapshot();
    base.add(s.system_samples, s.system_a);
    vTaskDelay(pdMS_TO_TICKS(kStepMs));
  }
  char text[32];
  snprintf(text, sizeof(text), "hum=on for=%u", static_cast<unsigned>(kHwHumOnMs / 1000u));
  order(text);
  HwAverage on;
  bool averaging       = false;
  bool fault           = false;
  bool stopped         = false;
  bool was_written     = false;
  const uint32_t t0    = esp_log_timestamp();
  const uint32_t avg_t = t0 + kHwHumOnMs - kHwHumAvgMs;
  while (esp_log_timestamp() - t0 < kHwHumOnMs - kStepMs) {
    if ((s_stop_reason = mustStop()) != nullptr) {
      order(kAllOff);
      return hwMake(FTEST_SKIP, s_stop_reason);
    }
    const SensorsSnapshot s = sensorsSnapshot();
    const ActuatorsStatus a = actuatorsStatus();
    // The overload line only speaks of the humidifier while its switch is
    // closed, and closed since the sample before (the rule of the actuators
    // module): not while it is still open, nor at the closing edge.
    fault       = fault || (a.usb_fault && a.humidifier_written && was_written);
    was_written = a.humidifier_written;
    if (!averaging && static_cast<int32_t>(esp_log_timestamp() - avg_t) >= 0) {
      averaging = true;
      on.start(s.system_samples);
    } else if (averaging) {
      stopped = stopped || !a.humidifier_written;
      on.add(s.system_samples, s.system_a);
    }
    vTaskDelay(pdMS_TO_TICKS(kStepMs));
  }
  order(kAllOff);
  return hwJudgeHumidifier(base.any() && on.any(), on.mean() - base.mean(), fault, stopped);
}

// The buzzer: the alarm test sounds it, and the operator says whether it
// was heard.
HwJudgement buzzerStep()
{
  if (!alarmsStartTest()) {
    return hwMake(FTEST_FAIL, "alarm test refused");
  }
  s_confirm_id = FTEST_MB_BUZZER;
  s_confirm    = -1;
  emit(FTEST_MB_BUZZER, FTEST_CONFIRM, "heard?");
  const uint32_t t0 = esp_log_timestamp();
  while (esp_log_timestamp() - t0 < FTEST_CONFIRM_TIMEOUT_MS) {
    if ((s_stop_reason = mustStop()) != nullptr) {
      s_confirm_id = FTEST_ID_NONE;
      return hwMake(FTEST_SKIP, s_stop_reason);
    }
    const int c = s_confirm.load();
    if (c >= 0) {
      s_confirm_id = FTEST_ID_NONE;
      return c ? hwMake(FTEST_PASS, "heard") : hwMake(FTEST_FAIL, "not heard");
    }
    vTaskDelay(pdMS_TO_TICKS(kStepMs));
  }
  s_confirm_id = FTEST_ID_NONE;
  return hwMake(FTEST_WARN, "no answer");
}

HwJudgement afeSpiStep()
{
  uint32_t seq0 = 0;
  (void)spo2Reading(&seq0);
  if (!waitMs(500)) {
    return hwMake(FTEST_SKIP, s_stop_reason);
  }
  uint32_t seq1 = 0;
  (void)spo2Reading(&seq1);
  char d[FTEST_DETAIL_MAX + 1];
  snprintf(d, sizeof(d), "%u samples in 0.5 s", static_cast<unsigned>(seq1 - seq0));
  return hwMake(seq1 != seq0 ? FTEST_PASS : FTEST_FAIL, d);
}

void runActive(unsigned id)
{
  emit(id, FTEST_RUNNING, nullptr);
  switch (id) {
  case FTEST_MB_STANDBY:
    emit(id, standby());
    break;
  case FTEST_MB_ACTUATORS:
    actuatorsStep();
    break;
  case FTEST_MB_FAN_RPM:
    if (!s_fan_ran) {
      // Alone (RUN,13): the fan test first.
      const HwJudgement f = fanStep();
      if (f.status == FTEST_SKIP) {
        emit(id, f);
        break;
      }
    }
    emit(id, hwJudgeFanRpm(s_fan));
    break;
  case FTEST_MB_HUMID_USB:
    emit(id, humidifierStep());
    break;
  case FTEST_MB_BUZZER:
    emit(id, buzzerStep());
    break;
  case FTEST_MB_AFE_SPI:
    emit(id, afeSpiStep());
    break;
  default:
    emit(id, FTEST_SKIP, "not in DC");
    break;
  }
}

bool isActive(unsigned id)
{
  for (uint8_t a : kActive) {
    if (a == id) {
      return true;
    }
  }
  return false;
}

// {"ts":<ms>,"values":{...}} with the time of the board when it has one
// (the server stamps it otherwise): when, the verdict, the counts and the
// keys of the steps that failed.
void buildReport(const HwTally &t)
{
  uint8_t last[FTEST_MB_COUNT];
  portENTER_CRITICAL(&s_mux);
  memcpy(last, s_last, sizeof(last));
  portEXIT_CRITICAL(&s_mux);
  char failed[120] = "";
  size_t f = 0;
  for (unsigned i = 0; i < FTEST_MB_COUNT; i++) {
    if (last[i] == FTEST_FAIL) {
      const int w = snprintf(failed + f, sizeof(failed) - f, "%s%s", f > 0 ? "," : "", ftest_id_key(i));
      if (w < 0 || static_cast<size_t>(w) >= sizeof(failed) - f) {
        failed[f] = '\0'; // no half key: the keys that fit; the count says how many there were
        break;
      }
      f += static_cast<size_t>(w);
    }
  }
  const char *verdict = s_stop_reason != nullptr ? "STOPPED" : t.fail > 0 ? "FAIL" : "PASS";
  char values[300];
  snprintf(values, sizeof(values),
           "{\"hwTestResult\":\"%s\",\"hwTestPass\":%u,\"hwTestFail\":%u,\"hwTestWarn\":%u,"
           "\"hwTestSkip\":%u,\"hwTestFailed\":\"%s\"}",
           verdict, t.pass, t.fail, t.warn, t.skip, failed);
  const time_t now = time(nullptr);
  portENTER_CRITICAL(&s_mux);
  if (now > 1700000000) { // a set clock (2023 on)
    snprintf(s_report, sizeof(s_report), "{\"ts\":%lld000,\"values\":%s}", static_cast<long long>(now), values);
  } else {
    snprintf(s_report, sizeof(s_report), "%s", values);
  }
  s_report_seq++;
  portEXIT_CRITICAL(&s_mux);
}

void task(void *)
{
  ESP_LOGW(TAG, "hardware test started (%s)", s_only == FTEST_ID_NONE ? "all" : ftest_id_key(s_only));
  s_stop_reason = nullptr;
  s_fan_ran     = false;
  portENTER_CRITICAL(&s_mux);
  s_tally = HwTally();
  portEXIT_CRITICAL(&s_mux);

  if (s_only != FTEST_ID_NONE) {
    if (isActive(s_only)) {
      runActive(s_only);
    } else {
      emit(s_only, FTEST_RUNNING, nullptr);
      emit(s_only, passive(s_only));
    }
  } else {
    for (uint8_t id : kPassive) {
      emit(id, FTEST_RUNNING, nullptr);
    }
    for (uint8_t id : kPassive) {
      emit(id, passive(id));
    }
    for (uint8_t id : kActive) {
      if (s_stop_reason == nullptr) {
        s_stop_reason = mustStop();
      }
      if (s_stop_reason != nullptr) {
        emit(id, FTEST_SKIP, s_stop_reason);
      } else {
        runActive(id);
      }
    }
  }
  order(kAllOff);

  portENTER_CRITICAL(&s_mux);
  const HwTally t = s_tally;
  s_runs++;
  portEXIT_CRITICAL(&s_mux);
  if (s_only == FTEST_ID_NONE) {
    buildReport(t);
  }
  char line[FTEST_TX_LINE_MAX];
  if (s_only == FTEST_ID_NONE && ftest_format_done(line, sizeof(line), t.pass, t.fail, t.skip, t.warn) > 0) {
    push(line);
  }
  ESP_LOGW(TAG, "hardware test over: %u pass, %u fail, %u skip, %u warn%s%s", t.pass, t.fail, t.skip, t.warn,
           s_stop_reason != nullptr ? ", ended: " : "", s_stop_reason != nullptr ? s_stop_reason : "");
  s_running = false;
  vTaskDelete(nullptr);
}

} // namespace

void hwTestInit(const char *fw)
{
  snprintf(s_fw, sizeof(s_fw), "%s", fw != nullptr ? fw : "DC");
  memset(s_last, FTEST_ID_NONE, sizeof(s_last));
  if (s_lines == nullptr) {
    s_lines = xQueueCreate(FTEST_TX_QUEUE_LEN, FTEST_TX_LINE_MAX);
  }
}

bool hwTestStart(unsigned id, bool control_on, FtestReject *reject)
{
  if (id != FTEST_ID_NONE && !ftest_id_is_mb(id)) {
    *reject = FTEST_REJECT_UNKNOWN_ID;
    return false;
  }
  if (s_running.load()) {
    *reject = FTEST_REJECT_BUSY;
    return false;
  }
  if (control_on || actuatorsStatus().unit_orders_fan) {
    *reject = FTEST_REJECT_CONTROL_ACTIVE;
    return false;
  }
  if (s_lines == nullptr) {
    *reject = FTEST_REJECT_BUSY;
    return false;
  }
  // Lines of a run that ended but were not sent yet (its SKIPs and its
  // DONE) would be taken by the display as lines of this one.
  xQueueReset(s_lines);
  s_only       = id;
  s_abort      = false;
  s_confirm    = -1;
  s_started_ms = esp_log_timestamp();
  s_running    = true;
  // Read here and not in the step: the stack of the task of the test comes
  // out of this same memory, and with it counted the step failed whenever it
  // met a TLS handshake of the ThingsBoard client (finding PRB-146). The
  // memory the board has is what it has without the test.
  s_heap_at_start = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  if (xTaskCreate(task, "hw_test", kStackBytes, nullptr, 4, nullptr) != pdPASS) {
    s_running = false;
    *reject   = FTEST_REJECT_BUSY;
    return false;
  }
  return true;
}

void hwTestAbort(void)
{
  if (s_running.load()) {
    s_abort = true;
    actuatorsBenchCommand(kAllOff);
  }
}

void hwTestConfirm(unsigned id, bool ok)
{
  if (s_running.load() && id == s_confirm_id.load()) {
    s_confirm = ok ? 1 : 0;
  }
}

bool hwTestTakeLine(char *buf, size_t len)
{
  if (s_lines == nullptr || len < FTEST_TX_LINE_MAX) {
    return false;
  }
  return xQueueReceive(s_lines, buf, 0) == pdTRUE;
}

bool hwTestRunning(void) { return s_running.load(); }

size_t hwTestJson(char *buf, size_t len)
{
  portENTER_CRITICAL(&s_mux);
  uint8_t last[FTEST_MB_COUNT];
  memcpy(last, s_last, sizeof(last));
  const HwTally t     = s_tally;
  const uint32_t runs = s_runs;
  portEXIT_CRITICAL(&s_mux);
  int n = snprintf(buf, len, "{\"running\":%s,\"runs\":%u,\"pass\":%u,\"fail\":%u,\"skip\":%u,\"warn\":%u,\"last\":{",
                   s_running.load() ? "true" : "false", static_cast<unsigned>(runs), t.pass, t.fail, t.skip, t.warn);
  bool first = true;
  for (unsigned i = 0; i < FTEST_MB_COUNT && n > 0 && static_cast<size_t>(n) < len; i++) {
    if (last[i] == FTEST_ID_NONE) {
      continue;
    }
    n += snprintf(buf + n, len - n, "%s\"%s\":%u", first ? "" : ",", ftest_id_key(i), last[i]);
    first = false;
  }
  if (n > 0 && static_cast<size_t>(n) < len) {
    n += snprintf(buf + n, len - n, "}}");
  }
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}

size_t hwTestReportJson(char *buf, size_t len, uint32_t *seq)
{
  portENTER_CRITICAL(&s_mux);
  const bool pending = s_report_seq != s_sent_seq;
  const size_t n     = pending ? strlen(s_report) : 0;
  const bool fits    = n > 0 && n < len;
  if (fits) {
    memcpy(buf, s_report, n + 1);
    *seq = s_report_seq;
  }
  portEXIT_CRITICAL(&s_mux);
  return fits ? n : 0;
}

void hwTestReportSent(uint32_t seq)
{
  portENTER_CRITICAL(&s_mux);
  s_sent_seq = seq; // a newer run since then stays pending
  portEXIT_CRITICAL(&s_mux);
}
