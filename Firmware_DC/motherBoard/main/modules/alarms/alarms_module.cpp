#include "modules/alarms/alarms_module.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cstring>

#include "esp_log.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "alarm_bench.h"
#include "alarm_policy.h"
#include "control_types.h"
#include "drivers/buzzer.h"
// alarm_test.h is not included on purpose: it defines ALARM_TEST_IDLE as 0xFF
// and protocol.h as 255, and the compiler takes the two spellings as a clash.
#include "modules/actuators/actuators_module.h"
#include "modules/control/alarm_machine.h"
#include "modules/sensors/sensors_module.h"
#include "protocol/CommTask.h"
#include "nvs_kv_store.h"
#include "system/system_clock.h"

namespace {

const char *TAG = "ALARM";

bool s_start_beep = false; // set before the alarm task exists, read by it once

constexpr TickType_t kPeriod         = pdMS_TO_TICKS(5);
constexpr uint32_t kStackBytes       = 4096;
constexpr UBaseType_t kPriority      = 6; // above the sensors (4) and the link (5)
constexpr uint32_t kStoreStackBytes  = 4096;
constexpr UBaseType_t kStorePriority = 2;
constexpr UBaseType_t kRequestQueueLen = 16;
constexpr UBaseType_t kEventQueueLen   = 32;
constexpr UBaseType_t kLogQueueLen     = 12;
constexpr TickType_t kAuxWait          = pdMS_TO_TICKS(20);

constexpr uint32_t kBuzzerPeak = kBuzzerPeakDuty;
// Beep of a cold start (testBuzzer() of the current firmware,
// BUZZER_BEEP_DURATION_MS): the one audible check the operator gets that the
// alarm buzzer works before using the incubator. Not given when a therapy is
// resumed after a reset, as today.
constexpr uint32_t kStartBeepMs = 300;
// A rail reading older than this is no reading (and no undervoltage alarm).
constexpr uint32_t kSupplyReadingMaxAgeMs = 5000;

// NVS of the history: the current firmware's (security.cpp).
const char *const kHistoryNamespace = "alm_hist";
const char *const kHistoryKey       = "blob";
constexpr size_t kHistoryBlobMax    = 256;

struct Request {
  enum class Kind : uint8_t { Silence, SilenceAll, Reset, Test, Window, Bench, Declare };
  Kind kind;
  AlarmId id;
  bool on;
  AlarmBenchCommand bench;
};

AlarmEngine s_engine; // owned by the alarm task
AlarmSim s_sim;       // owned by the alarm task
float s_air_cutout_c  = 0.0f;
float s_skin_cutout_c = 0.0f;

QueueHandle_t s_requests = nullptr;
QueueHandle_t s_events   = nullptr;
QueueHandle_t s_store    = nullptr; // one history blob waiting to be written
QueueHandle_t s_log      = nullptr; // messages of the alarm task waiting to be written
std::atomic<bool> s_events_lost{false};

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED; // guards everything below
AlarmsStatus s_status = {};
AlarmHistoryEntry s_history[ALARM_HISTORY_CAPACITY];
size_t s_history_count = 0;
struct SimView {
  SimMode mode;
  float value;
  uint32_t left_ms;
} s_sim_view[kSimChannels] = {};
struct Diag {
  uint32_t cycles;
  uint32_t cycle_us_last;
  uint32_t cycle_us_max;
  uint32_t requests_dropped;
  uint32_t events_dropped;
  uint32_t logs_dropped;
  uint32_t history_writes;
  uint32_t history_write_errors;
  bool history_restored;
} s_diag = {};

uint32_t nowMs(void)
{
  return esp_log_timestamp();
}

// The alarm task never writes to the log itself: a line takes milliseconds to
// leave through the serial port, and its cycle is 5 ms. It leaves the text in
// a queue and the auxiliary task writes it.
struct LogLine {
  esp_log_level_t level;
  char text[100];
};

void say(esp_log_level_t level, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void say(esp_log_level_t level, const char *fmt, ...)
{
  LogLine line;
  line.level = level;
  va_list args;
  va_start(args, fmt);
  std::vsnprintf(line.text, sizeof(line.text), fmt, args);
  va_end(args);
  if (xQueueSend(s_log, &line, 0) != pdTRUE) {
    portENTER_CRITICAL(&s_mux);
    s_diag.logs_dropped++;
    portEXIT_CRITICAL(&s_mux);
  }
}

// --- inputs -------------------------------------------------------------------

// What the checks look at, taken from the last result of the other tasks. A
// temperature sensor whose last reading failed keeps its last good value
// (finding PRB-87, alarm_detectors.h): the snapshot only takes good readings.
AlarmInputs readInputs(uint32_t now)
{
  const SensorsSnapshot s = sensorsSnapshot();
  const HmiLinkStatus hmi = CommunicationHost_Status();

  AlarmInputs in        = {};
  in.air_c              = alarmHeldTemperature(s.air_c, s.air_ok_ms);
  in.humidity_pct       = alarmHeldHumidity(s.humidity_pct, s.humidity_ok_ms, now);
  in.skin_c             = alarmHeldTemperature(s.skin_c, s.skin_ok_ms);
  in.air_redundant_c    = (s.air_redundant_ok_ms != 0 &&
                        alarmStampAgeMs(s.air_redundant_ok_ms, now) <= kAirSensorStaleMs)
                              ? s.air_redundant_c
                              : 0.0f;
  in.air_ok_ms          = s.air_ok_ms;
  in.skin_ok_ms         = s.skin_ok_ms;
  in.sensors_started_ms = s.started_ms;

  in.temperature_control   = hmi.temperature_control;
  in.humidity_control      = hmi.humidity_control;
  in.skin_mode             = (hmi.control_mode == CONTROL_SKIN_MODE);
  in.desired_temperature_c = hmi.desired_temperature;
  in.desired_humidity_pct  = static_cast<float>(hmi.desired_humidity);
  in.air_cutout_c          = s_air_cutout_c;
  in.skin_cutout_c         = s_skin_cutout_c;

  in.supply_monitor_present = s.system_monitor_present;
  // alarmStampAgeMs(): a reading stamped after `now` was taken is new, not
  // 49 days old.
  const bool supply_fresh =
      s.system_ok_ms != 0 && alarmStampAgeMs(s.system_ok_ms, now) <= kSupplyReadingMaxAgeMs;
  in.system_voltage = supply_fresh ? s.system_v : 0.0f;

  in.hmi_ever_seen    = hmi.ever_seen;
  in.hmi_last_line_ms = hmi.last_line_ms;

  // The fan, as the control task last decided and measured it.
  const ActuatorsStatus act = actuatorsStatus();
  in.fan_has_feedback       = act.fan_setup.has_feedback;
  in.fan_pid_enabled        = act.fan_setup.pid_enabled;
  in.fan_commanded          = act.fan.commanded;
  in.fan_energised          = act.fan.energised;
  in.fan_loop_closed        = act.fan.loop_closed;
  in.fan_rpm                = act.fan_rpm;
  in.fan_pid_output         = static_cast<float>(act.fan.pid_output);
  in.lamp_fault             = act.lamp_fault;

  in.mains_samples = s.mains_samples;
  in.mains_valid   = s.mains_valid;
  in.mains_present = s.mains_present;
  in.battery_low   = s.battery_low;

  in.heater_monitor_lost  = s.heater_monitor_present && s.heater_monitor_lost;
  in.heater_monitor_fails = s.heater_monitor_fails;

  in.charger_fault      = s.charger_comm_fault;
  in.humidifier_tripped = act.humidifier.tripped;
  return in;
}

// --- requests -----------------------------------------------------------------

bool post(const Request &r)
{
  if (s_requests == nullptr) {
    return false;
  }
  if (xQueueSend(s_requests, &r, 0) != pdTRUE) {
    portENTER_CRITICAL(&s_mux);
    s_diag.requests_dropped++;
    portEXIT_CRITICAL(&s_mux);
    return false;
  }
  return true;
}

void handleBench(const AlarmBenchCommand &c, uint32_t now)
{
  switch (c.kind) {
    case AlarmBenchCommand::Kind::Sim:
      s_sim.set(c.channel, c.mode, c.value, now, c.last_ms);
      say(ESP_LOG_WARN, "bench: measurement %d of the alarm checks %s", static_cast<int>(c.channel),
               c.mode == SimMode::Real ? "real again" : c.mode == SimMode::Fail ? "FAILING" : "MADE UP");
      break;
    case AlarmBenchCommand::Kind::ClearSim:
      s_sim.clear();
      say(ESP_LOG_WARN, "bench: every measurement real again");
      break;
    case AlarmBenchCommand::Kind::Force:
      s_engine.force(c.id, true);
      say(ESP_LOG_WARN, "bench: condition %d FORCED", static_cast<int>(c.id));
      break;
    case AlarmBenchCommand::Kind::Release:
      s_engine.force(c.id, false);
      say(ESP_LOG_WARN, "bench: condition %d released", static_cast<int>(c.id));
      break;
    case AlarmBenchCommand::Kind::ReleaseAll:
      for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
        s_engine.force(static_cast<AlarmId>(i), false);
      }
      say(ESP_LOG_WARN, "bench: every forced condition released");
      break;
    case AlarmBenchCommand::Kind::Window:
      s_engine.detectors().startStabilization(now, c.minutes);
      say(ESP_LOG_WARN, "bench: stabilisation window with %u min left",
               static_cast<unsigned>(c.minutes));
      break;
  }
}

// Returns whether the display must be told at once.
bool handle(const Request &r, uint32_t now)
{
  switch (r.kind) {
    case Request::Kind::Silence: {
      const int state = s_engine.silence(r.id, r.on, now);
      say(ESP_LOG_INFO, "audio of alarm %d %s by the operator (state %d)", static_cast<int>(r.id),
               r.on ? "paused" : "resumed", state);
      return true;
    }
    case Request::Kind::SilenceAll:
      s_engine.silenceAll(now);
      say(ESP_LOG_INFO, "audio of every active alarm paused by the operator");
      return true;
    case Request::Kind::Reset: {
      int refused    = 0;
      const int done = s_engine.resetLatched(r.id, now, &refused);
      say(ESP_LOG_WARN, "manual reset of latched alarms (%d): %d reset, %d refused",
               static_cast<int>(r.id), done, refused);
      return done > 0;
    }
    case Request::Kind::Test:
      if (s_engine.startTest(now)) {
        say(ESP_LOG_INFO, "alarm test started");
        return true;
      }
      say(ESP_LOG_WARN, "alarm test refused: an alarm is being signalled, or a test is running");
      return false;
    case Request::Kind::Window:
      s_engine.detectors().startStabilization(now);
      say(ESP_LOG_INFO, "therapy switched on: stabilisation window of %u min started",
               static_cast<unsigned>(kAlarmStabilizationMin));
      return false;
    case Request::Kind::Bench:
      handleBench(r.bench, now);
      return false;
    case Request::Kind::Declare:
      if (s_engine.declare(r.id, now)) {
        say(ESP_LOG_ERROR, "start-up test: condition %d DECLARED", static_cast<int>(r.id));
      } else {
        // Never silently: a fault somebody found would go unannounced.
        say(ESP_LOG_ERROR, "start-up test: condition %d REFUSED, it is NOT announced",
            static_cast<int>(r.id));
      }
      return false;
  }
  return false;
}

// --- history ------------------------------------------------------------------

void publishHistory(void)
{
  AlarmHistoryEntry copy[ALARM_HISTORY_CAPACITY] = {};
  const size_t n = alarm_history_count();
  for (size_t i = 0; i < n && i < ALARM_HISTORY_CAPACITY; ++i) {
    copy[i] = *alarm_history_get(i);
  }
  portENTER_CRITICAL(&s_mux);
  memcpy(s_history, copy, sizeof(copy));
  s_history_count = n;
  portEXIT_CRITICAL(&s_mux);
}

void restoreHistory(void)
{
  alarm_history_init();
  NvsKvStore kv;
  uint8_t blob[kHistoryBlobMax];
  size_t len = sizeof(blob);
  bool restored = false;
  if (kv.getBlob(kHistoryNamespace, kHistoryKey, blob, &len) == KvStatus::Ok) {
    restored = alarm_history_deserialize(blob, len);
    if (!restored) {
      ESP_LOGW(TAG, "stored alarm history of another format (%u bytes): starts empty",
               static_cast<unsigned>(len));
    }
  }
  s_diag.history_restored = restored;
  // An alarm that was active when the board restarted (finding PRB-46): nothing
  // would close its entry. Closed here, with no time of end. Not written now:
  // the same is done at every start, and the next change of the history
  // stores it.
  const size_t closed = alarm_history_close_open();
  ESP_LOGI(TAG, "alarm history: %u entries restored, %u left open by the restart closed",
           static_cast<unsigned>(alarm_history_count()), static_cast<unsigned>(closed));
  publishHistory();
}

// Hands the history to the storage task. The queue holds one blob: a newer
// one replaces the one still waiting.
void storeHistory(void)
{
  uint8_t blob[kHistoryBlobMax] = {};
  if (alarm_history_serialize(blob, sizeof(blob)) == 0) {
    say(ESP_LOG_ERROR, "alarm history does not fit its buffer: not stored");
    return;
  }
  xQueueOverwrite(s_store, blob);
}

// Auxiliary task, low priority: what the alarm task must not wait for. Writes
// its messages to the log and the history to NVS.
void auxTask(void *)
{
  NvsKvStore kv;
  static uint8_t blob[kHistoryBlobMax];
  static LogLine line;
  const size_t size = alarm_history_blob_size();
  for (;;) {
    if (xQueueReceive(s_log, &line, kAuxWait) == pdTRUE) {
      ESP_LOG_LEVEL(line.level, TAG, "%s", line.text);
    }
    if (xQueueReceive(s_store, blob, 0) != pdTRUE) {
      continue;
    }
    const bool ok = kv.setBlob(kHistoryNamespace, kHistoryKey, blob, size) == KvStatus::Ok;
    portENTER_CRITICAL(&s_mux);
    s_diag.history_writes++;
    if (!ok) {
      s_diag.history_write_errors++;
    }
    portEXIT_CRITICAL(&s_mux);
    if (!ok) {
      ESP_LOGE(TAG, "alarm history not stored");
    }
  }
}
// --- the task -----------------------------------------------------------------

void publish(const AlarmOutputs &out, bool simulated, bool tell_display, uint32_t now,
             uint32_t cycle_us)
{
  uint8_t state[ALARM_COUNT] = {};
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    state[i] = static_cast<uint8_t>(alarm_machine_state(static_cast<AlarmId>(i)));
  }
  SimView sim[kSimChannels];
  for (int i = 0; i < kSimChannels; ++i) {
    const SimChannel c = static_cast<SimChannel>(i);
    sim[i]             = SimView{s_sim.mode(c), s_sim.value(c), s_sim.leftMs(c, now)};
  }
  const uint32_t window_left = s_engine.detectors().stabilizationRemainingMs(now);
  const uint32_t hum_window_left = s_engine.detectors().humidityStabilizationRemainingMs(now);
  const MainsDetector mains  = s_engine.detectors().mainsDetector();
  const uint32_t forced      = s_engine.forcedMask();

  portENTER_CRITICAL(&s_mux);
  s_status.running              = true;
  s_status.bitmask              = out.bitmask;
  s_status.silenced             = out.silenced;
  s_status.latched              = out.latched;
  s_status.forced               = forced;
  s_status.count                = out.count;
  memcpy(s_status.state, state, sizeof(state));
  s_status.any_silenceable      = out.any_silenceable;
  s_status.silence_left_ms      = out.silence_left_ms;
  s_status.test_priority        = out.test_priority;
  s_status.heater_must_cut      = out.heater_must_cut;
  s_status.fan_must_cut         = out.fan_must_cut;
  s_status.humidifier_must_cut  = out.humidifier_must_cut;
  s_status.lamp_must_cut        = out.lamp_must_cut;
  s_status.blocks_control_start = out.blocks_control_start;
  s_status.audio_required       = out.audio_required;
  s_status.audible_priority     = static_cast<uint8_t>(out.audible_priority);
  s_status.buzzer_duty          = out.buzzer_duty;
  s_status.window_left_ms       = window_left;
  s_status.hum_window_left_ms   = hum_window_left;
  s_status.mains_seen           = mains.mains_seen;
  s_status.mains_absent         = mains.absent_confirmed;
  s_status.mains_absent_streak  = mains.absent_streak;
  s_status.mains_present_streak = mains.present_streak;
  s_status.simulated            = simulated;
  if (tell_display || out.event_count > 0) {
    s_status.change_seq++;
  }
  memcpy(s_sim_view, sim, sizeof(sim));
  s_diag.cycles++;
  s_diag.cycle_us_last = cycle_us;
  if (cycle_us > s_diag.cycle_us_max) {
    s_diag.cycle_us_max = cycle_us;
  }
  portEXIT_CRITICAL(&s_mux);
}

void alarmTask(void *)
{
  if (esp_task_wdt_add(nullptr) != ESP_OK) {
    say(ESP_LOG_ERROR, "alarm task not watched by the watchdog");
  }
  bool was_cutting_heater = false;
  bool was_simulated      = false;
  bool start_beep         = s_start_beep;
  const uint32_t start_beep_ms = nowMs();
  TickType_t wake         = xTaskGetTickCount();
  for (;;) {
    const int64_t t0   = esp_timer_get_time();
    const uint32_t now = nowMs();

    bool tell_display = false;
    Request r;
    while (xQueueReceive(s_requests, &r, 0) == pdTRUE) {
      tell_display = handle(r, now) || tell_display;
    }

    AlarmInputs in       = readInputs(now);
    const bool simulated = s_sim.apply(&in, now);
    AlarmOutputs out     = s_engine.cycle(in, now, systemClockNowEpoch(), kBuzzerPeak);

    // The buzzer: the alarm signal, or the beep of a cold start while no alarm
    // asks for audio. An alarm always goes first.
    if (start_beep && (out.audio_required || now - start_beep_ms >= kStartBeepMs)) {
      start_beep = false;
    }
    if (start_beep) {
      out.buzzer_duty = kBuzzerPeak;
    }
    buzzerSetDuty(out.buzzer_duty);

    for (int i = 0; i < out.event_count; ++i) {
      const AlarmEvent &e = out.events[i];
      say(ESP_LOG_WARN, "alarm %d %s (priority %d)", static_cast<int>(e.id),
               e.active ? "RAISED" : "cleared", static_cast<int>(alarm_priority(e.id)));
      if (xQueueSend(s_events, &e, 0) != pdTRUE) {
        s_events_lost.store(true);
        portENTER_CRITICAL(&s_mux);
        s_diag.events_dropped++;
        portEXIT_CRITICAL(&s_mux);
      }
    }
    if (out.history_dirty) {
      publishHistory();
      storeHistory();
    }
    // The cuts are applied by the control task (modules/actuators). The one of
    // the heater is said here; the one of the fan, there.
    if (out.heater_must_cut != was_cutting_heater) {
      was_cutting_heater = out.heater_must_cut;
      say(ESP_LOG_WARN, "the alarms %s the heater", out.heater_must_cut ? "CUT" : "no longer cut");
    }
    if (simulated != was_simulated) {
      was_simulated = simulated;
      if (!simulated) {
        say(ESP_LOG_WARN, "bench: the alarm checks see only real measurements again");
      }
    }

    publish(out, simulated, tell_display, now,
            static_cast<uint32_t>(esp_timer_get_time() - t0));
    esp_task_wdt_reset();
    vTaskDelayUntil(&wake, kPeriod);
  }
}

// --- JSON ---------------------------------------------------------------------

struct Writer {
  char *buf;
  size_t len;
  size_t used;

  void add(const char *fmt, ...) __attribute__((format(printf, 2, 3)))
  {
    if (used >= len) {
      return;
    }
    va_list args;
    va_start(args, fmt);
    const int n = std::vsnprintf(buf + used, len - used, fmt, args);
    va_end(args);
    if (n > 0) {
      used += static_cast<size_t>(n);
    }
  }
};

const char *const kSimNames[kSimChannels] = {"air", "skin", "hum", "volt", "mains", "hmon"};

} // namespace

void alarmsStart(const DeviceSettings &settings, bool restore_state)
{
  if (s_requests != nullptr) {
    return;
  }
  s_air_cutout_c  = settings.airTemperatureSetMax;
  s_skin_cutout_c = settings.skinTemperatureSetMax;

  s_engine.init();
  restoreHistory();
  if (restore_state) {
    // Resuming a therapy that was running: no stabilisation window
    // (RESTART_ALARM_GRACE_MINS = 0 of the current firmware).
    s_engine.detectors().startStabilization(nowMs(), 0);
    ESP_LOGI(TAG, "resumed after a reset: stabilisation window closed");
  }

  // Silent from here on; it sounds only from the alarm task.
  buzzerInit();
  s_start_beep = !restore_state;

  s_requests = xQueueCreate(kRequestQueueLen, sizeof(Request));
  s_events   = xQueueCreate(kEventQueueLen, sizeof(AlarmEvent));
  s_store    = xQueueCreate(1, kHistoryBlobMax);
  s_log      = xQueueCreate(kLogQueueLen, sizeof(LogLine));
  if (s_requests == nullptr || s_events == nullptr || s_store == nullptr || s_log == nullptr ||
      xTaskCreate(auxTask, "alm_aux", kStoreStackBytes, nullptr, kStorePriority, nullptr) !=
          pdPASS ||
      xTaskCreate(alarmTask, "alarms", kStackBytes, nullptr, kPriority, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "ALARM SYSTEM NOT STARTED");
    return;
  }
  ESP_LOGI(TAG, "alarm system started: cut-outs air %.1f C, skin %.1f C; buzzer %s",
           static_cast<double>(s_air_cutout_c), static_cast<double>(s_skin_cutout_c),
           buzzerReady() ? "ready" : "FAILED");
}

AlarmsStatus alarmsStatus(void)
{
  portENTER_CRITICAL(&s_mux);
  const AlarmsStatus copy = s_status;
  portEXIT_CRITICAL(&s_mux);
  return copy;
}

bool alarmsSilence(AlarmId id, bool on)
{
  if (id <= ALARM_NONE || id >= ALARM_COUNT) {
    return false;
  }
  Request r = {};
  r.kind    = Request::Kind::Silence;
  r.id      = id;
  r.on      = on;
  return post(r);
}

bool alarmsSilenceAll(void)
{
  Request r = {};
  r.kind    = Request::Kind::SilenceAll;
  return post(r);
}

bool alarmsResetLatched(AlarmId id)
{
  if (id < ALARM_NONE || id >= ALARM_COUNT) {
    return false;
  }
  Request r = {};
  r.kind    = Request::Kind::Reset;
  r.id      = id;
  return post(r);
}

bool alarmsStartTest(void)
{
  Request r = {};
  r.kind    = Request::Kind::Test;
  return post(r);
}

bool alarmsStartStabilization(void)
{
  Request r = {};
  r.kind    = Request::Kind::Window;
  return post(r);
}

bool alarmsDeclare(AlarmId id)
{
  Request r = {};
  r.kind    = Request::Kind::Declare;
  r.id      = id;
  return post(r);
}

bool alarmsTakeEvent(AlarmEvent *event)
{
  return s_events != nullptr && xQueueReceive(s_events, event, 0) == pdTRUE;
}

bool alarmsEventsLost(void)
{
  return s_events_lost.exchange(false);
}

size_t alarmsHistory(AlarmHistoryEntry *out, size_t max)
{
  portENTER_CRITICAL(&s_mux);
  const size_t n = (s_history_count < max) ? s_history_count : max;
  memcpy(out, s_history, n * sizeof(AlarmHistoryEntry));
  portEXIT_CRITICAL(&s_mux);
  return n;
}

bool alarmsBenchCommand(const char *text)
{
  AlarmBenchCommand cmds[kAlarmBenchMaxCommands];
  int count = 0;
  if (s_requests == nullptr || !alarmBenchParse(text, cmds, kAlarmBenchMaxCommands, &count)) {
    return false;
  }
  // All or nothing: the queue must have room for the whole text.
  if (uxQueueSpacesAvailable(s_requests) < static_cast<UBaseType_t>(count)) {
    return false;
  }
  bool ok = true;
  for (int i = 0; i < count; ++i) {
    Request r = {};
    r.kind    = Request::Kind::Bench;
    r.bench   = cmds[i];
    ok        = post(r) && ok;
  }
  return ok;
}

size_t alarmsJson(char *buf, size_t len)
{
  portENTER_CRITICAL(&s_mux);
  const AlarmsStatus st = s_status;
  const Diag diag       = s_diag;
  SimView sim[kSimChannels];
  memcpy(sim, s_sim_view, sizeof(sim));
  AlarmHistoryEntry history[ALARM_HISTORY_CAPACITY];
  const size_t history_count = s_history_count;
  memcpy(history, s_history, sizeof(history));
  portEXIT_CRITICAL(&s_mux);

  Writer out = {buf, len, 0};
  out.add("{\"running\":%s,\"mask\":\"0x%X\",\"silenced\":\"0x%X\",\"latched\":\"0x%X\","
          "\"forced\":\"0x%X\",\"count\":%d,\"active\":[",
          st.running ? "true" : "false", static_cast<unsigned>(st.bitmask),
          static_cast<unsigned>(st.silenced), static_cast<unsigned>(st.latched),
          static_cast<unsigned>(st.forced), st.count);
  bool first = true;
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    if (st.state[i] == ALARM_STATE_INACTIVE) {
      continue;
    }
    out.add("%s{\"id\":%d,\"state\":%u,\"prio\":%d}", first ? "" : ",", i,
            static_cast<unsigned>(st.state[i]),
            static_cast<int>(alarm_priority(static_cast<AlarmId>(i))));
    first = false;
  }
  out.add("],\"test\":%u,\"silence_left_s\":%u,\"silenceable\":%s,\"audio\":%s,\"audible_prio\":%u,"
          "\"buzzer\":\"%s\",\"duty\":%u",
          static_cast<unsigned>(st.test_priority),
          static_cast<unsigned>((st.silence_left_ms + 999u) / 1000u),
          st.any_silenceable ? "true" : "false", st.audio_required ? "true" : "false",
          static_cast<unsigned>(st.audible_priority), buzzerReady() ? "ok" : "FAILED",
          static_cast<unsigned>(st.buzzer_duty));
  out.add(",\"would_cut_heater\":%s,\"would_cut_fan\":%s,\"would_cut_humidifier\":%s,"
          "\"would_cut_lamp\":%s,\"blocks_start\":%s,\"window_left_s\":%u,"
          "\"hum_window_left_s\":%u",
          st.heater_must_cut ? "true" : "false", st.fan_must_cut ? "true" : "false",
          st.humidifier_must_cut ? "true" : "false", st.lamp_must_cut ? "true" : "false",
          st.blocks_control_start ? "true" : "false",
          static_cast<unsigned>(st.window_left_ms / 1000u),
          static_cast<unsigned>(st.hum_window_left_ms / 1000u));
  out.add(",\"mains\":{\"seen\":%s,\"absent\":%s,\"streak\":[%u,%u]}",
          st.mains_seen ? "true" : "false", st.mains_absent ? "true" : "false",
          static_cast<unsigned>(st.mains_absent_streak),
          static_cast<unsigned>(st.mains_present_streak));

  out.add(",\"sim\":{");
  first = true;
  for (int i = 0; i < kSimChannels; ++i) {
    if (sim[i].mode == SimMode::Real) {
      continue;
    }
    if (sim[i].mode == SimMode::Fail) {
      out.add("%s\"%s\":\"fail\"", first ? "" : ",", kSimNames[i]);
    } else {
      out.add("%s\"%s\":%.2f", first ? "" : ",", kSimNames[i], static_cast<double>(sim[i].value));
    }
    out.add(",\"%s_left_s\":%u", kSimNames[i], static_cast<unsigned>(sim[i].left_ms / 1000u));
    first = false;
  }
  out.add("},\"history\":[");
  for (size_t i = 0; i < history_count; ++i) {
    const AlarmHistoryEntry &e = history[i];
    out.add("%s{\"id\":%u,\"prio\":%u,\"resolved\":%u,\"raised\":%lu,\"cleared\":%lu,\"limit\":%d,"
            "\"value\":%d}",
            (i == 0) ? "" : ",", static_cast<unsigned>(e.id), static_cast<unsigned>(e.priority),
            static_cast<unsigned>(e.resolved), static_cast<unsigned long>(e.raisedEpoch),
            static_cast<unsigned long>(e.clearedEpoch), static_cast<int>(e.limitCenti),
            static_cast<int>(e.valueCenti));
  }
  out.add("],\"history_restored\":%s,\"history_writes\":%u,\"history_write_errors\":%u",
          diag.history_restored ? "true" : "false", static_cast<unsigned>(diag.history_writes),
          static_cast<unsigned>(diag.history_write_errors));
  out.add(",\"cycles\":%u,\"cycle_us\":%u,\"cycle_us_max\":%u,\"requests_dropped\":%u,"
          "\"events_dropped\":%u,\"logs_dropped\":%u}",
          static_cast<unsigned>(diag.cycles), static_cast<unsigned>(diag.cycle_us_last),
          static_cast<unsigned>(diag.cycle_us_max), static_cast<unsigned>(diag.requests_dropped),
          static_cast<unsigned>(diag.events_dropped), static_cast<unsigned>(diag.logs_dropped));
  return (out.used < len) ? out.used : 0;
}
