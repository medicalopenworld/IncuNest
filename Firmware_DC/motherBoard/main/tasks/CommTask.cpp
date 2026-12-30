#include "protocol/CommTask.h"

#include <cinttypes>
#include <cstdio>
#include <cstring>

#include "driver/uart.h"
#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "alarm_detectors.h"
#include "config/board.h"
#include "hmi_alarms.h"
#include "modules/actuators/actuators_module.h"
#include "modules/alarms/alarms_module.h"
#include "modules/baby/baby_module.h"
#include "modules/spo2/spo2_module.h"
#include "modules/control/alarm_machine.h"
#include "modules/sensors/sensors_module.h"
#include "modules/util/time_protocol.h"
#include "phototherapy_timer.h"
#include "protocol.h"
#include "service_hours_proto.h"
#include "service_store.h"
#include "usage_hours.h"
#include "settings_keys.h"
#include "nvs_kv_store.h"
#include "system/hw_test.h"
#include "system/stored_settings.h"
#include "system/family_state.h"
#include "system/system_clock.h"
#include "modem_link.h"
#include "system/modem_manager.h"
#include "system/tb_client.h"
#include "system/wifi_manager.h"
#include "wifi_policy.h"

// The numbers of CTRL,NET are those of ModemShown.
static_assert(static_cast<int>(ModemShown::Off) == NET_MODEM_OFF, "CTRL,NET");
static_assert(static_cast<int>(ModemShown::Online) == NET_MODEM_ONLINE, "CTRL,NET");
static_assert(static_cast<int>(ModemShown::Denied) == NET_MODEM_DENIED, "CTRL,NET");
static_assert(static_cast<int>(ModemShown::NoData) == NET_MODEM_NO_DATA, "CTRL,NET");
static_assert(kModemShownMax == NET_MODEM_NO_DATA, "CTRL,NET");

namespace {

const char *TAG = "COMM";

constexpr uart_port_t kUart       = UART_NUM_1;
constexpr int kUartRxBytes        = 2048;
constexpr size_t kLineMax         = 256;
constexpr TickType_t kRxWait      = pdMS_TO_TICKS(10);
// sscanf of doubles, NVS writes, the log and, deepest of all, the files of
// the baby profiles (LittleFS). The least free stack seen is in /debug/state,
// board.baby.comm_stack_free.
constexpr uint32_t kStackBytes    = 8192;
constexpr UBaseType_t kPriority   = 5;
constexpr UBaseType_t kInjectQueueLen = 4;

constexpr uint32_t kStatePeriodMs   = 1000;
constexpr uint32_t kTelPeriodMs     = 1000;
constexpr uint32_t kTelOffsetMs     = 500; // CTRL,TEL goes between two CTRL,STATE
constexpr uint32_t kTimePeriodMs    = 10000;
constexpr uint32_t kServicePeriodMs = 3600UL * 1000UL; // SERVICE_BCAST_PERIOD_MS
constexpr uint32_t kBabyPeriodMs    = 1000; // minutes of therapy of each baby

constexpr int HW_NUM       = 19;
constexpr char HW_REVISION = 'A';

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED; // guards s_status and s_last_line_ms
volatile bool s_bench_stall = false; // bench: stop feeding the task watchdog
HmiLinkStatus s_status = {};
uint32_t s_last_line_ms = 0;

// Owned by the communication task.
bool s_state_requested   = false;
bool s_service_requested = false;
bool s_family_requested  = false; // CTRL,FAMILY even if nothing changed
DeviceSettings s_applied = {};
// Temperature or humidity ordered on by the last command (or resumed at
// start-up): with the phototherapy, what keeps a baby in charge.
bool s_thermal_ordered = false;
HmiPersisted s_persisted;
NvsKvStore s_kv;
ServiceStore s_service;
UsageHours s_usage; // hours of use; written to s_applied and NVS every 15 min
void usageSave(); // below, with usageTick()
int32_t s_serial_number = 0;
char s_fw_version[20]   = "DC";
QueueHandle_t s_inject  = nullptr;
// Remote restart: CTRL,RESTART to send, and its answer from the display.
volatile bool s_hmi_restart_request = false;
volatile bool s_hmi_restart_acked   = false;
// The timer of the phototherapy (step B4). The board owns it.
PhototherapyTimer s_photo_timer;
bool s_photo_timer_stored = false; // a time left is stored (namespace "photo")

void sendLine(const char *line)
{
  uart_write_bytes(kUart, line, strlen(line));
}

// The pulse oximeter on the link: CTRL,PROBE, CTRL,VIT and CTRL,PPG. Only the
// communication task touches it.
Spo2Link s_spo2(sendLine);

// --- transmission -----------------------------------------------------------

// --- alarms -------------------------------------------------------------------

Language unitLanguage(void)
{
  return static_cast<Language>(s_applied.language);
}

void sendAlarm(AlarmId id, bool active)
{
  char msg[ALARM_LINE_BUF_SIZE];
  if (hmiFormatAlarm(msg, sizeof(msg), id, active, unitLanguage()) == 0) {
    ESP_LOGE(TAG, "CTRL,ALM %d does not fit: not sent", static_cast<int>(id));
    return;
  }
  sendLine(msg);
}

// One CTRL,ALM for every condition in `mask`; with `all`, also one "cleared"
// for every condition that is not in it.
void resendAlarms(uint32_t mask, bool all)
{
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    const bool active = (mask & (1u << i)) != 0;
    if (active || all) {
      sendAlarm(static_cast<AlarmId>(i), active);
    }
  }
}

void send_alarm_history_to_hmi(void)
{
  static char msg[ALARM_HISTORY_LINE_BUF_SIZE]; // too large for the stack of this task
  AlarmHistoryEntry entries[ALARM_HISTORY_CAPACITY];
  const size_t n = alarmsHistory(entries, ALARM_HISTORY_CAPACITY);
  if (hmiFormatAlarmHistory(msg, sizeof(msg), entries, n, unitLanguage()) == 0) {
    ESP_LOGE(TAG, "CTRL,ALM_HISTORY does not fit: not sent");
    return;
  }
  sendLine(msg);
}

void send_state_to_hmi(void)
{
  portENTER_CRITICAL(&s_mux);
  const HmiCommand cmd = s_status.last_cmd;
  portEXIT_CRITICAL(&s_mux);

  const SensorsSnapshot sensors = sensorsSnapshot();

  HmiStateFields f = {};
  // `act` is the echo of what the display orders, as in the current firmware
  // (the display drops an order that is not confirmed within 10 s): bit 0 is
  // the temperature control (B2) and bit 1 the humidity control (B3). `photo`
  // (B4) is the order of the phototherapy as the board holds it: what the
  // display sent, minus a late line after its timer was over, and off once
  // the timer is over. The echo says what was ordered, not what is being
  // done: with a control or the lamp held off by an alarm it is still set,
  // or the display would drop the order. What brings the temperature control
  // back when the alarm goes is reviewTemperatureBlock().
  f.actuation        = cmd.actuation & 3; // bit 0: temperature; bit 1: humidity
  f.controlMode      = cmd.controlMode;
  f.airSetpoint      = cmd.desiredAirTemperature;
  f.skinSetpoint     = cmd.desiredSkinTemperature;
  f.humiditySetpoint = cmd.desiredHumidity;
  f.phototherapy     = s_applied.phototherapy ? 1 : 0;
  // Alarms: the real state of the alarm system, never the echo of the display.
  const AlarmsStatus alarms = alarmsStatus();
  f.audioSilenced   = hmiAudioSilencedField(alarms.bitmask, alarms.any_silenceable);
  f.serialNumber    = static_cast<long>(s_serial_number);
  f.hwNumber        = HW_NUM;
  f.hwRevision      = HW_REVISION;
  f.fwVersion       = s_fw_version;
  f.alarmCount      = alarms.count;
  f.skinModeEnabled = cmd.skinModeEnabled;
  // The WiFi of the product (E1.3); the 2G (E1.4) when there is no WiFi.
  const WifiManagerStatus wifi   = wifiManagerStatus();
  const ModemManagerStatus modem = modemManagerStatus();
  const bool by_2g               = wifi.comm_status == COMM_STATUS_NONE && modem.ppp_up;
  const TbClientStatus tb        = tbClientStatus();
  const bool server_2g           = tb.path == TbPath::Cellular && tb.state == TbClientState::Connected;
  f.commStatus                   = !by_2g ? wifi.comm_status : server_2g ? COMM_STATUS_GPRS_SERVER : COMM_STATUS_GPRS;
  const uint32_t now_ms       = esp_log_timestamp();
  const long photo_left_s     = s_photo_timer.remainingSeconds(now_ms);
  f.photoTimeRemaining        = s_photo_timer.remainingField(now_ms); // MM.SS, 0 without a timer
  portENTER_CRITICAL(&s_mux);
  s_status.photo_timer_active = s_photo_timer.active();
  s_status.photo_left_s       = static_cast<uint32_t>(photo_left_s);
  portEXIT_CRITICAL(&s_mux);
  f.language           = s_applied.language;
  f.skinProbeState =
      sensorReadingFresh(sensors.skin_ok_ms) ? SKIN_PROBE_VALID : SKIN_PROBE_NOT_CONNECTED;
  f.alarmBitmask    = alarms.bitmask;
  f.silencedBitmask = alarms.silenced;
  f.alarmTest       = alarms.running ? alarms.test_priority : ALARM_TEST_IDLE;
  f.silenceLeftS    = hmiSilenceLeftField(alarms.silence_left_ms);
  f.latchedBitmask  = alarms.latched;
  f.linkBars  = by_2g ? modemLinkBars(modem.csq) : (wifi.comm_status != COMM_STATUS_NONE) ? wifi.bars : -1;
  f.activeSeq = babyModuleActiveSeq();

  char msg[256];
  if (hmiFormatState(msg, sizeof(msg), f) == 0) {
    ESP_LOGE(TAG, "CTRL,STATE does not fit: not sent");
    return;
  }
  sendLine(msg);
  // The 2G as the display shows it (Settings, INFO), with every state.
  if (hmiFormatNet(msg, sizeof(msg), modem.shown) > 0) {
    sendLine(msg);
  }
  // The alarms being signalled go with every state (once a second): a display
  // that has just started, or that lost a line, learns of them here.
  if (alarms.count > 0) {
    resendAlarms(alarms.bitmask, false);
  }
}

void send_tel_to_hmi(void)
{
  const SensorsSnapshot sensors = sensorsSnapshot();
  const double telAir =
      sensorReadingFresh(sensors.air_ok_ms) ? sensors.air_c : PROTO_TEL_TEMP_UNAVAILABLE;
  const double telSkin =
      sensorReadingFresh(sensors.skin_ok_ms) ? sensors.skin_c : PROTO_TEL_TEMP_UNAVAILABLE;
  const int telHum = sensorReadingFresh(sensors.humidity_ok_ms)
                         ? static_cast<int>(sensors.humidity_pct)
                         : PROTO_TEL_HUM_UNAVAILABLE;
  char msg[64];
  snprintf(msg, sizeof(msg), "CTRL,TEL,%.1f,%.1f,%d,%d\n", telAir, telSkin, telHum,
           wifiManagerStatus().comm_status);
  sendLine(msg);
  // Heater duty: the one really written to the heater, 0..255, after the
  // supply cap and the alarm cut. The current firmware sends the output of the
  // loop instead, which the supply cap can leave far above what is applied
  // (finding PRB-58). Humidifier: its on-time in the window of 5 s, on the same
  // 0..255 scale, and 0 whenever it is not allowed to run; the current
  // firmware sends the output of its loop whatever happens.
  const ActuatorsStatus act     = actuatorsStatus();
  const HumidifierOutputs &hum  = act.humidifier;
  const bool hum_runs           = hum.regulating && !hum.cut && !hum.no_reading;
  const double hum_share        = hum_runs ? hum.pid_output_ms / kHumidifierWindowMs : 0.0;
  const unsigned hum_duty       = (hum_share <= 0.0)   ? 0u
                                  : (hum_share >= 1.0) ? 255u
                                                       : static_cast<unsigned>(hum_share * 255.0 + 0.5);
  snprintf(msg, sizeof(msg), "CTRL,DUTY,%u,%u\n", static_cast<unsigned>(act.heater_written),
           hum_duty);
  sendLine(msg);
}

void send_time_to_hmi(void)
{
  char msg[56];
  snprintf(msg, sizeof(msg), "CTRL,TIME,%lu,%d,%d,%d\n",
           static_cast<unsigned long>(systemClockNowEpoch()), static_cast<int>(tz_source_quarters()),
           static_cast<int>(tz_source_origin()), static_cast<int>(systemClockSource()));
  sendLine(msg);
}

void send_service_to_hmi(void)
{
  ServiceReport rep = {};
  s_service.buildReport(s_applied, &rep);
  char msg[128];
  if (service_proto_build_report(msg, sizeof(msg), &rep) == 0) {
    ESP_LOGE(TAG, "CTRL,SERVICE does not fit: not sent");
    return;
  }
  sendLine(msg);
}

// --- reception --------------------------------------------------------------

void count(uint32_t HmiLinkStatus::*counter)
{
  portENTER_CRITICAL(&s_mux);
  (s_status.*counter)++;
  portEXIT_CRITICAL(&s_mux);
}

void publishApplied(void)
{
  portENTER_CRITICAL(&s_mux);
  s_status.actuation              = s_applied.actuation;
  s_status.control_mode           = s_applied.controlMode;
  s_status.temperature_control    = s_applied.temperatureControl;
  s_status.humidity_control       = s_applied.humidityControl;
  s_status.desired_temperature    = s_applied.desiredControlTemperature;
  s_status.desired_humidity       = s_applied.desiredControlHumidity;
  s_status.phototherapy_requested = s_applied.phototherapy;
  s_status.language               = s_applied.language;
  portEXIT_CRITICAL(&s_mux);
}

// --- the timer of the phototherapy ---------------------------------------------

// photoTimerPersist() of the current firmware: same namespace, keys and types.
void storePhotoTimer(int minutes)
{
  using namespace settings_keys;
  // Marked first: if the write fails half way, the next "forget" still tries.
  s_photo_timer_stored = true;
  if (s_kv.setU8(NS_PHOTO, KEY_PHOTO_TIMER_ACTIVE, 1) != KvStatus::Ok ||
      s_kv.setI32(NS_PHOTO, KEY_PHOTO_TIMER_MINS, minutes) != KvStatus::Ok) {
    ESP_LOGE(TAG, "phototherapy timer: the time left (%d min) could NOT be stored", minutes);
  }
}

// photoTimerForget(): only when something is stored. It is asked for with
// every line of the display that says "off", once a second.
void forgetPhotoTimer(void)
{
  if (!s_photo_timer_stored) {
    return;
  }
  if (s_kv.eraseNamespace(settings_keys::NS_PHOTO) == KvStatus::Ok) {
    s_photo_timer_stored = false;
  } else {
    ESP_LOGE(TAG, "phototherapy timer: the stored time left could NOT be cleared");
  }
}

void applyPhotoTimerEvents(const PhotoTimerEvents &ev)
{
  if (ev.store) {
    storePhotoTimer(ev.minutes);
  }
  if (ev.forget) {
    forgetPhotoTimer();
  }
  if (ev.started) {
    ESP_LOGI(TAG, "phototherapy timer: %d min", ev.minutes);
  }
  if (ev.stopped) {
    ESP_LOGI(TAG, "phototherapy timer stopped by the display");
  }
  if (ev.filtered_log) {
    ESP_LOGW(TAG, "photo=1 of the display ignored: its timer is over (a late line); "
                  "waiting for its photo=0");
  }
}

// An order whose write to the NVS failed is written again, once a second
// until it is stored (finding PRB-128): a reset that restores must not resume
// what the operator switched off.
void storePendingOrders(uint32_t now)
{
  static uint32_t last_try_ms = 0;
  static bool was_pending     = false;
  if (!s_persisted.retry || (now - last_try_ms) < 1000) {
    return;
  }
  last_try_ms = now;
  if (!was_pending) {
    ESP_LOGE(TAG, "ORDER NOT STORED: the write to the NVS failed, trying again every second");
    was_pending = true;
  }
  if (hmiStorePending(s_applied, &s_persisted, s_kv)) {
    ESP_LOGW(TAG, "order stored at last");
    was_pending = false;
  }
}

// The alarms that keep the temperature control off, looked at in every turn
// and not only when an order comes (finding A-01 of the audit of 2026-12-26):
// the display of IncuNest-DC does not repeat its orders, so nothing else
// would bring the control back when the alarm ends.
void reviewTemperatureBlock(void)
{
  portENTER_CRITICAL(&s_mux);
  const HmiCommand last = s_status.last_cmd;
  portEXIT_CRITICAL(&s_mux);
  if (!hmiReviewTemperatureBlock(last, alarmsStatus().blocks_control_start, &s_applied, s_kv)) {
    return;
  }
  publishApplied();
  s_state_requested = true;
  if (s_applied.temperatureControl) {
    ESP_LOGW(TAG, "temperature control back ON: the alarm that held it off is over");
  } else {
    ESP_LOGW(TAG, "temperature control held OFF by an alarm that blocks it");
  }
}

// The notice of a therapy that a cold start left interrupted (finding PRB-78):
// ALARM_THERAPY_INTERRUPTED, declared once, which latches. This task only.
enum class InterruptedNotice : uint8_t {
  None,      // nothing to tell, or already over
  ToDeclare, // found at start-up, not yet taken by the alarms
  Declared,  // taken, not yet seen as signalled
  Signalled, // being told: it ends with a manual reset or a therapy ordered on
};
InterruptedNotice s_interrupted = InterruptedNotice::None;

void reviewInterruptedTherapy(void)
{
  if (s_interrupted == InterruptedNotice::None) {
    return;
  }
  const bool signalled = (alarmsStatus().bitmask & (1u << ALARM_THERAPY_INTERRUPTED)) != 0;
  switch (s_interrupted) {
  case InterruptedNotice::ToDeclare:
    if (alarmsDeclare(ALARM_THERAPY_INTERRUPTED)) {
      s_interrupted = InterruptedNotice::Declared;
    }
    break;
  case InterruptedNotice::Declared:
    if (signalled) {
      s_interrupted = InterruptedNotice::Signalled;
    }
    break;
  case InterruptedNotice::Signalled:
    if (!signalled) {
      portENTER_CRITICAL(&s_mux);
      const HmiCommand last = s_status.last_cmd;
      portEXIT_CRITICAL(&s_mux);
      hmiStoreSessionOrder(last, &s_applied, &s_persisted, s_kv);
      s_interrupted = InterruptedNotice::None;
      ESP_LOGW(TAG, "the notice of the interrupted therapy is over: the stored order is now the "
                    "one of this session (actuation %u, phototherapy %d)",
               static_cast<unsigned>(s_applied.actuation), s_applied.phototherapy ? 1 : 0);
    }
    break;
  case InterruptedNotice::None:
    break;
  }
}

// The temperature control off for 15 minutes with a registered baby that has
// not gone out (decision of 2026-12-22): ALARM_BABY_CONTROL_OFF, which
// latches. Declared once per switching off: reset by hand on the display it
// does not come back until the control has run again. When the reason is
// over (control on, baby out with the mother or discharged) it is reset from
// here; the request goes in the same queue as the declaration, behind it.
// This task only.
bool s_control_off_told = false;

void reviewControlOffWithBaby(void)
{
  if (babyModuleControlOffDue()) {
    if (!s_control_off_told && alarmsDeclare(ALARM_BABY_CONTROL_OFF)) {
      s_control_off_told = true;
    }
    return;
  }
  if (s_control_off_told && alarmsResetLatched(ALARM_BABY_CONTROL_OFF)) {
    s_control_off_told = false;
  }
}

// The time is over: the lamp goes off whatever the display says or does not
// say (it may be lost: the board does not need it to end the session).
void photoTimerTick(uint32_t now)
{
  const PhotoTimerEvents ev = s_photo_timer.tick(now);
  if (ev.expired) {
    s_applied.phototherapy = false;
    if (s_persisted.phototherapy != 0) {
      if (s_kv.setU8(settings_keys::NS_STATE, settings_keys::KEY_PHOTO_ACTIVE, 0) == KvStatus::Ok) {
        s_persisted.phototherapy = 0;
      } else {
        s_persisted.retry = true; // storePendingOrders() tries again (finding PRB-128)
      }
    }
    publishApplied();
    s_state_requested = true;
    ESP_LOGW(TAG, "phototherapy timer over: phototherapy OFF");
    // If it was the last therapy nobody is in charge any more: no command of
    // the display comes to say so.
    babyModuleOnCommand(s_thermal_ordered);
  }
  applyPhotoTimerEvents(ev);
}

void handleCommand(const char *line)
{
  HmiCommand cmd = {};
  if (!hmiParseCommand(line, &cmd)) {
    count(&HmiLinkStatus::rx_malformed);
    ESP_LOGW(TAG, "command line of the display malformed: dropped whole");
    return;
  }
  // The phototherapy first: its timer may be over in this very pass, and a
  // line from before the display learned of it must not switch the lamp on
  // again. What is applied and stored is the order after that filter.
  const uint32_t now = esp_log_timestamp();
  photoTimerTick(now);
  const PhotoTimerEvents photo =
      s_photo_timer.command(cmd.phototherapyMode != 0, cmd.photoMinutesRemaining, now);
  applyPhotoTimerEvents(photo);
  HmiCommand applied       = cmd;
  applied.phototherapyMode = photo.photo_on ? 1 : 0;
  const bool photo_was     = s_applied.phototherapy;

  // A heater fault, a fan failure or undervoltage being signalled keeps
  // temperature control off (ongoingCriticalWiringAlarm() of the current firmware).
  const HmiApplyResult r =
      hmiApplyCommand(applied, alarmsStatus().blocks_control_start, &s_applied, &s_persisted, s_kv);
  if (r.actuationTurnedOn) {
    alarmsStartStabilization();
  }
  // A therapy ordered on answers the notice of the interrupted one (finding
  // PRB-78). If the request cannot be queued the notice stays, and the
  // operator resets it on the display.
  if (s_interrupted != InterruptedNotice::None &&
      (applied.actuation != actuation::kOff || applied.phototherapyMode != 0)) {
    alarmsResetLatched(ALARM_THERAPY_INTERRUPTED);
  }
  if (s_applied.phototherapy != photo_was) {
    ESP_LOGI(TAG, "phototherapy ordered %s by the display%s", s_applied.phototherapy ? "ON" : "off",
             !s_applied.phototherapy ? "" : s_photo_timer.active() ? ", with a timer" : ", no timer");
    s_state_requested = true;
  }
  // The baby in charge: the one the assistant of the display chose, from the
  // moment any therapy is ordered on until the last one is ordered off. The
  // phototherapy counts, after its timer filter. As the current firmware, it
  // is the order that counts here, not what an alarm lets run.
  const uint32_t baby_before = babyModuleActiveSeq();
  s_thermal_ordered          = (cmd.actuation & 3) != 0;
  babyModuleOnCommand(s_thermal_ordered || s_applied.phototherapy);
  if (babyModuleActiveSeq() != baby_before) {
    s_state_requested = true; // field 24 of CTRL,STATE
  }

  portENTER_CRITICAL(&s_mux);
  s_status.last_cmd = cmd;
  s_status.has_cmd  = true;
  s_status.rx_commands++;
  portEXIT_CRITICAL(&s_mux);
  publishApplied();

  if (r.setpointRejected || r.humidityRejected) {
    ESP_LOGW(TAG, "command: set point out of range ignored (air %.2f, skin %.2f, humidity %.2f)",
             cmd.desiredAirTemperature, cmd.desiredSkinTemperature, cmd.desiredHumidity);
  }
  if (r.actuationTurnedOn || r.modeChanged || r.setpointChanged || r.humidityChanged) {
    ESP_LOGI(TAG, "command: act=%d mode=%d -> temperature=%d (%.2f C) humidity=%d (%u %%), "
                  "photo=%d",
             cmd.actuation, cmd.controlMode, s_applied.temperatureControl ? 1 : 0,
             static_cast<double>(s_applied.desiredControlTemperature),
             s_applied.humidityControl ? 1 : 0,
             static_cast<unsigned>(s_applied.desiredControlHumidity),
             s_applied.phototherapy ? 1 : 0);
  }
  // `mute` of the command line is not acted on: hmiParseCommand() only takes
  // 0. The display silences alarm by alarm (HMI,ALM_SILENCE).
  if (r.languageChanged) {
    ESP_LOGI(TAG, "language %d", cmd.language);
    resendAlarms(alarmsStatus().bitmask, false); // their texts, in the new language
  }
}

void handleRtcSeed(const char *line)
{
  uint32_t epoch = 0;
  int tzq = 0, tzsrc = 0;
  if (!time_protocol_parse_rtc_seed(line, &epoch, &tzq, &tzsrc)) {
    count(&HmiLinkStatus::rx_malformed);
    return;
  }
  if (systemClockSet(epoch, PROTO_TIME_SOURCE_RTC)) {
    if (tzsrc != TZ_SOURCE_NONE) {
      tz_source_set(tzq, static_cast<TzSource>(tzsrc));
    }
    ESP_LOGI(TAG, "clock seeded from the RTC of the display, epoch %lu, tzq %d",
             static_cast<unsigned long>(epoch), tzq);
  } else {
    ESP_LOGI(TAG, "RTC seed of the display declined: a better source set the clock");
  }
}

void handleSetTime(const char *line)
{
  uint32_t epoch = 0;
  int tzq        = 0;
  const bool ok  = hmiParseSetTime(line, &epoch, &tzq) && systemClockSetManual(epoch, tzq);
  sendLine(ok ? "CTRL,TIME_ACK,0\n" : "CTRL,TIME_ACK,1\n");
  if (ok) {
    // The new time at once, not at the next broadcast (up to 10 s later): the
    // display shows the board's time, and would keep the old one on the
    // screen right after telling the operator that the time was set.
    send_time_to_hmi();
    ESP_LOGI(TAG, "clock set by hand from the display, epoch %lu UTC, zone %d quarters",
             static_cast<unsigned long>(epoch), tzq);
  } else {
    count(&HmiLinkStatus::rx_malformed);
    ESP_LOGW(TAG, "HMI,SET_TIME rejected");
  }
}

void handleServiceDone(const char *line)
{
  uint8_t id = 0;
  if (!service_proto_parse_done(line, &id)) {
    count(&HmiLinkStatus::rx_malformed);
    ESP_LOGW(TAG, "HMI,SERVICE_DONE malformed: dropped");
    return;
  }
  // The base of the service is the lifetime hours of now: write first what
  // was counted since the last write.
  usageSave();
  if (s_service.markDone(s_kv, id, s_applied, systemClockNowEpoch())) {
    ESP_LOGI(TAG, "service %u registered: base %.1f h", static_cast<unsigned>(id),
             static_cast<double>(s_service.base(id)));
    s_service_requested = true;
  } else {
    ESP_LOGE(TAG, "service %u: not stored", static_cast<unsigned>(id));
  }
}

void handleAlarmLine(HmiLine kind, const char *line)
{
  AlarmId id = ALARM_NONE;
  bool on    = false;
  bool ok    = false;
  switch (kind) {
  case HmiLine::AlmSilence:
    ok = hmiParseAlmSilence(line, &id, &on) && alarmsSilence(id, on);
    break;
  case HmiLine::AlmReset:
    ok = hmiParseAlmReset(line, &id) && alarmsResetLatched(id);
    break;
  case HmiLine::AlmTest:
    ok = hmiIsAlmTest(line) && alarmsStartTest();
    break;
  case HmiLine::AlmHistoryReq:
    ok = hmiIsAlmHistoryReq(line);
    if (ok) {
      send_alarm_history_to_hmi();
    }
    break;
  case HmiLine::AlmDescReq:
    ok = hmiParseAlmDescReq(line, &id);
    if (ok) {
      char msg[ALARM_LINE_BUF_SIZE + 16];
      if (hmiFormatAlarmDesc(msg, sizeof(msg), id, unitLanguage()) != 0) {
        sendLine(msg);
      }
    }
    break;
  default:
    break;
  }
  if (!ok) {
    count(&HmiLinkStatus::rx_malformed);
    ESP_LOGW(TAG, "alarm line of the display malformed or not taken: dropped");
  }
}

// HMI,PROFILE_* and HMI,WEIGHT_HISTORY_REQ: the baby assistant of the display,
// its Babies screen and "weigh now". The answers, when there are any, are
// sent from inside.
void handleProfileLine(const char *line)
{
  const uint32_t baby_before = babyModuleActiveSeq();
  const BabyLineResult res   = babyModuleHandleLine(line);
  if (res.type == BABY_MSG_NONE) {
    count(&HmiLinkStatus::rx_malformed);
  }
  if (babyModuleActiveSeq() != baby_before) {
    s_state_requested = true; // the baby in charge was discharged
  }
  if (res.type == BABY_MSG_DISCHARGE && res.ok) {
    familyOnDischarge(); // a discharge ends the family notice, as in the current firmware
  }
}

// Once a second: the minutes of each therapy of the baby in charge.
// Hours of use (UsageHours): counted every second with the state of the
// therapies, as the minutes of each baby are.
void usageTick(bool photo_exposure, uint32_t now)
{
  static uint32_t last_ms = 0;
  const uint32_t elapsed  = (last_ms == 0) ? 0 : now - last_ms;
  last_ms                 = (now != 0) ? now : 1;
  const UsageInputs in    = {s_applied.temperatureControl, s_applied.humidityControl,
                             s_applied.phototherapy, photo_exposure};
  s_usage.count(in, elapsed);
  float hours[USAGE_COUNT];
  for (uint8_t c = 0; c < USAGE_COUNT; c++) {
    hours[c] = s_usage.hours(s_applied, static_cast<UsageCounter>(c));
  }
  portENTER_CRITICAL(&s_mux);
  memcpy(s_status.usage_h, hours, sizeof(s_status.usage_h));
  portEXIT_CRITICAL(&s_mux);
}

void usageSave()
{
  const bool ok = s_usage.save(s_kv, s_applied);
  portENTER_CRITICAL(&s_mux);
  if (ok) {
    s_status.usage_saves++;
  } else {
    s_status.usage_save_errors++;
  }
  portEXIT_CRITICAL(&s_mux);
  if (!ok) {
    ESP_LOGE(TAG, "hours of use: a write failed, kept for the next try");
  }
}

void babyTick(uint32_t now)
{
  const ActuatorsStatus act = actuatorsStatus();
  const AlarmsStatus alarms = alarmsStatus();
  // Phototherapy: only real exposure counts. The lamp is being driven by its
  // control (not just ordered, not held off by an alarm, not a bench order)
  // and no lamp fault is declared: without current the therapy is not given.
  const bool photo_exposure = s_applied.phototherapy && act.lamp.lit && act.bench_lamp == 0 &&
                              alarms.state[ALARM_PHOTO_LAMP_FAULT] == ALARM_STATE_INACTIVE;
  // Temperature and humidity: while their control is on. A control that a
  // wiring alarm did not let start is not on.
  babyModuleTick(photo_exposure, s_applied.temperatureControl, s_applied.humidityControl, now);
  usageTick(photo_exposure, now);
}

void handleUnhandled(const char *line)
{
  static uint32_t last_log_ms = 0;
  char tag[sizeof(s_status.last_unhandled)];
  hmiLineTag(line, tag, sizeof(tag));
  portENTER_CRITICAL(&s_mux);
  s_status.rx_unhandled++;
  memcpy(s_status.last_unhandled, tag, sizeof(tag));
  portEXIT_CRITICAL(&s_mux);

  const uint32_t now = esp_log_timestamp();
  if (last_log_ms == 0 || now - last_log_ms >= 10000) {
    last_log_ms = (now != 0) ? now : 1;
    ESP_LOGW(TAG, "line of the display not handled in this stage: %s", tag);
  }
}

// The hardware test (E1.5): HMI,FTEST,START|RUN,<id>|ABORT|CONFIRM,<id>,<0|1>.
void handleFtest(const char *after_prefix)
{
  FtestHmiCmd cmd = {};
  if (!ftest_parse_hmi_cmd(after_prefix, &cmd)) {
    count(&HmiLinkStatus::rx_malformed);
    return;
  }
  FtestReject reject = FTEST_REJECT_BUSY;
  switch (cmd.type) {
  case FTEST_CMD_START:
  case FTEST_CMD_RUN: {
    const bool control_on = s_applied.temperatureControl || s_applied.humidityControl || s_applied.phototherapy;
    if (!hwTestStart(cmd.type == FTEST_CMD_START ? static_cast<unsigned>(FTEST_ID_NONE) : static_cast<unsigned>(cmd.id), control_on, &reject)) {
      char line[FTEST_TX_LINE_MAX];
      if (ftest_format_reject(line, sizeof(line), reject) > 0) {
        sendLine(line);
      }
      ESP_LOGW(TAG, "hardware test refused (%d)", static_cast<int>(reject));
    }
    break;
  }
  case FTEST_CMD_ABORT:
    hwTestAbort();
    break;
  case FTEST_CMD_CONFIRM:
    hwTestConfirm(cmd.id, cmd.ok);
    break;
  }
}

void parse_line(const char *line)
{
  const HmiLine kind = hmiClassify(line);
  if (kind == HmiLine::Noise) {
    count(&HmiLinkStatus::rx_noise);
    return;
  }
  // What keeps the link alive is the heartbeat of the display, when its loop
  // count moves: with the interface hung, its communication task still
  // writes (frozen screen, IEC 60601-2-19 201.12.2.101), and the link-lost
  // alarm must follow. Any line does while the display starts (hmi_link.h).
  static HmiAliveWatch alive_watch; // this task only
  const bool alive   = alive_watch.counts(kind, line);
  const uint32_t now = esp_log_timestamp();
  portENTER_CRITICAL(&s_mux);
  if (alive) {
    s_last_line_ms = (now != 0) ? now : 1;
  }
  s_status.ever_seen = true;
  s_status.rx_lines++;
  portEXIT_CRITICAL(&s_mux);

  switch (kind) {
  case HmiLine::Command:
    handleCommand(line);
    break;
  case HmiLine::UiReady:
    ESP_LOGI(TAG, "display ready (HMI,UI_READY)");
    s_state_requested   = true;
    s_service_requested = true;
    s_family_requested  = true;
    s_spo2.requestProbe(); // a display that starts with the probe applied must hear of it
    break;
  case HmiLine::Heartbeat:
    // Its only meaning is the liveness taken above.
    break;
  case HmiLine::ReqState:
    s_state_requested  = true;
    s_family_requested = true;
    s_spo2.requestProbe();
    break;
  case HmiLine::Boot: {
    int rst = 0, cnt = 0;
    if (hmiParseBoot(line, &rst, &cnt)) {
      portENTER_CRITICAL(&s_mux);
      s_status.display_last_reset = rst;
      s_status.display_boots      = cnt;
      portEXIT_CRITICAL(&s_mux);
      ESP_LOGW(TAG, "display boot count %d, last reset %d", cnt, rst);
    } else {
      count(&HmiLinkStatus::rx_malformed);
    }
    break;
  }
  case HmiLine::RestartAck:
    // Answer to CTRL,RESTART: the remote restart waits for it (remote_restart.cpp).
    ESP_LOGI(TAG, "HMI,RESTART_ACK");
    s_hmi_restart_acked = true;
    break;
  case HmiLine::RtcTime:
    handleRtcSeed(line);
    break;
  case HmiLine::SetTime:
    handleSetTime(line);
    break;
  case HmiLine::ServiceReq:
    s_service_requested = true;
    break;
  case HmiLine::ServiceDone:
    handleServiceDone(line);
    break;
  case HmiLine::Wifi: {
    // Network credentials. The line holds a password: nothing of it is logged
    // (the current firmware logs it: finding PRB-37), and the only copy goes to
    // the network task, the one that owns the WiFi driver (the current
    // firmware calls the driver from this task).
    WifiCredentials creds;
    const WifiCredCheck check = wifiParseHmiLine(line, &creds);
    if (check == WifiCredCheck::Ok && wifiManagerSetCredentials(creds.ssid, creds.password)) {
      count(&HmiLinkStatus::wifi_lines);
      ESP_LOGI(TAG, "WiFi network from the display: '%s', handed to the network task", creds.ssid);
    } else {
      count(&HmiLinkStatus::wifi_refused);
      ESP_LOGW(TAG, "WiFi network from the display refused: %s",
               check == WifiCredCheck::Ok ? "network task busy" : wifiCredCheckName(check));
    }
    wifiCredentialsWipe(&creds);
    break;
  }
  case HmiLine::AlmSilence:
  case HmiLine::AlmReset:
  case HmiLine::AlmTest:
  case HmiLine::AlmHistoryReq:
  case HmiLine::AlmDescReq:
    handleAlarmLine(kind, line);
    break;
  case HmiLine::Profile:
    handleProfileLine(line);
    break;
  case HmiLine::Other:
    if (strncmp(line, "HMI,FTEST,", 10) == 0) {
      handleFtest(line + 10);
      break;
    }
    handleUnhandled(line);
    break;
  case HmiLine::Noise:
    handleUnhandled(line);
    break;
  }
}

// Splits the stream into lines. A line longer than the buffer is dropped
// whole: nothing is ever done with part of a line.
void feed(const uint8_t *data, int len)
{
  static char line[kLineMax];
  static size_t used   = 0;
  static bool overflow = false;
  for (int i = 0; i < len; i++) {
    const char c = static_cast<char>(data[i]);
    if (c == '\r') {
      continue;
    }
    if (c == '\n') {
      if (overflow) {
        count(&HmiLinkStatus::rx_noise);
      } else if (used > 0) {
        line[used] = '\0';
        parse_line(line);
      }
      used     = 0;
      overflow = false;
    } else if (used < sizeof(line) - 1) {
      line[used++] = c;
    } else {
      overflow = true;
    }
  }
}

bool due(uint32_t now, uint32_t *next, uint32_t period)
{
  if (static_cast<int32_t>(now - *next) < 0) {
    return false;
  }
  *next += period;
  if (static_cast<int32_t>(now - *next) >= 0) {
    *next = now + period; // fell behind: do not send a burst to catch up
  }
  return true;
}

void Communication_Task(void *)
{
  const uint32_t start  = esp_log_timestamp();
  uint32_t next_state   = start;
  uint32_t next_tel     = start + kTelOffsetMs;
  uint32_t next_time    = start; // the first CTRL,TIME goes out at once
  uint32_t next_service = start + kServicePeriodMs;
  uint32_t next_baby    = start + kBabyPeriodMs;
  uint32_t next_usage   = start + UsageHours::kSavePeriodMs;
  bool link_was_alive   = false;
  uint32_t alarm_seq_sent = 0;
  HmiBattSent batt_sent   = {};
  ESP_LOGI(TAG, "link with the display started (UART%d, TX=IO%d RX=IO%d)", static_cast<int>(kUart),
           static_cast<int>(UART_MB_TX_PIN), static_cast<int>(UART_MB_RX_PIN));
  // The baby profiles, here and not before the task starts: mounting the
  // filesystem needs the stack of this task, and from now on only this task
  // touches them. Before the first CTRL,STATE, which carries the baby in
  // charge. A control or the phototherapy that goes on after a reset keeps
  // its baby.
  s_thermal_ordered = s_applied.temperatureControl;
  babyModuleInit(sendLine, s_applied.temperatureControl || s_applied.phototherapy);

  // In the task watchdog from here (mounting the filesystem above may take
  // longer than its 5 s on a first format): this task runs the phototherapy
  // timer, and a stuck task must not leave the lamp on past its time. The
  // watchdog restarts the board, which starts with every output off.
  const bool in_wdt = esp_task_wdt_add(nullptr) == ESP_OK;
  if (!in_wdt) {
    ESP_LOGE(TAG, "not in the task watchdog");
  }
  uint32_t turn_start = esp_log_timestamp();

  for (;;) {
    if (in_wdt && !s_bench_stall) {
      esp_task_wdt_reset();
    }
    // The longest turn of the loop (10 ms of it waiting for the UART), for the
    // bench: how far it is from the 5 s of the watchdog.
    const uint32_t turn_now = esp_log_timestamp();
    const uint32_t turn_ms  = turn_now - turn_start;
    turn_start              = turn_now;
    portENTER_CRITICAL(&s_mux);
    if (turn_ms > s_status.max_turn_ms) {
      s_status.max_turn_ms = turn_ms;
    }
    portEXIT_CRITICAL(&s_mux);

    uint8_t chunk[128];
    const int len = uart_read_bytes(kUart, chunk, sizeof(chunk), kRxWait);
    if (len > 0) {
      feed(chunk, len);
    }
    // Lines of the hardware test, as they come.
    char ftest_line[FTEST_TX_LINE_MAX];
    while (hwTestTakeLine(ftest_line, sizeof(ftest_line))) {
      sendLine(ftest_line);
    }
    if (s_hmi_restart_request) {
      s_hmi_restart_request = false;
      sendLine("CTRL,RESTART\n");
    }
    char injected[kLineMax];
    while (xQueueReceive(s_inject, injected, 0) == pdTRUE) {
      ESP_LOGW(TAG, "bench line injected");
      parse_line(injected);
    }

    const uint32_t now = esp_log_timestamp();
    photoTimerTick(now);
    reviewTemperatureBlock();
    storePendingOrders(now);
    reviewInterruptedTherapy();
    reviewControlOffWithBaby();
    // One whole copy of the reading of the pulse oximeter for this turn: the
    // state of the probe, the waveform and the vitals below belong to the
    // same instant. A turn that lasts more than 20 ms (a baby profile being
    // written) skips a sample of the waveform, as in the current firmware.
    uint32_t spo2_seq      = 0;
    const Spo2Reading spo2 = spo2Reading(&spo2_seq);
    s_spo2.poll(spo2, spo2_seq, now);
    const HmiLinkStatus status = CommunicationHost_Status();
    const bool link_alive = status.ever_seen && status.alive;
    if (link_alive != link_was_alive) {
      if (link_alive) {
        ESP_LOGI(TAG, "display heard");
      } else {
        ESP_LOGW(TAG, "display silent for more than %u ms",
                 static_cast<unsigned>(PROTO_HMI_LINK_TIMEOUT_MS));
      }
      link_was_alive = link_alive;
    }

    // Alarms: each change at once, in order. If the queue overflowed, the
    // state of every condition.
    AlarmEvent event;
    while (alarmsTakeEvent(&event)) {
      sendAlarm(event.id, event.active);
    }
    if (alarmsEventsLost()) {
      resendAlarms(alarmsStatus().bitmask, true);
    }
    const uint32_t alarm_seq = alarmsStatus().change_seq;
    if (alarm_seq != alarm_seq_sent) {
      alarm_seq_sent    = alarm_seq;
      s_state_requested = true; // the display repaints without waiting for the next second
    }

    const bool state_due       = due(now, &next_state, kStatePeriodMs);
    const bool state_requested = s_state_requested;
    if (s_state_requested || state_due) {
      s_state_requested = false;
      send_state_to_hmi();
    }
    // The family notice (CTRL,FAMILY): on a change, on its expiry (seen
    // here, so every turn) or when the display asks for the state.
    FamilyMsg family;
    if (familyTakeMsg(now, s_family_requested, &family)) {
      char line[FAMILY_URL_MAX + 24];
      if (family_proto_build(line, sizeof(line), &family) > 0) {
        sendLine(line);
      } else {
        ESP_LOGE(TAG, "CTRL,FAMILY does not fit, not sent");
      }
      s_family_requested = false;
    }
    // The battery gauge. Switched off today (PROTO_BATT_ENABLED = 0, see
    // protocol.h): without the line the display draws no indicator.
    if (PROTO_BATT_ENABLED) {
      const uint32_t report = sensorsSnapshot().battery_report;
      char batt[PROTO_BATT_LINE_MAX + 2];
      if (hmiBattDue(batt_sent, report, state_requested, now) &&
          hmiFormatBatt(batt, sizeof(batt), report) != 0) {
        sendLine(batt);
        batt_sent = HmiBattSent{report, now, true};
      }
    }
    if (due(now, &next_tel, kTelPeriodMs)) {
      send_tel_to_hmi();
      s_spo2.second(spo2, now);
      spo2NoteLink(s_spo2.counters());
    }
    // The time SNTP brought (E1.3): through time_source like any source, so
    // a manual time keeps its rank. Sent to the display at once when taken.
    uint32_t ntp_epoch = 0;
    if (wifiManagerTakeNtpTime(&ntp_epoch)) {
      const Proto_TimeSource was = systemClockSource();
      if (systemClockSet(ntp_epoch, PROTO_TIME_SOURCE_NTP)) {
        ESP_LOGI(TAG, "time from NTP: epoch %" PRIu32 " (source was %d)", ntp_epoch, static_cast<int>(was));
        next_time = now;
      } else {
        ESP_LOGI(TAG, "time from NTP not taken: epoch %" PRIu32 ", source %d ranks higher",
                 ntp_epoch, static_cast<int>(was));
      }
    }
    // The time and the time zone of the mobile network (E1.4). Its time ranks
    // below every other source: it is what is left without data.
    uint32_t nitz_epoch = 0;
    int nitz_quarters   = 0;
    if (modemManagerTakeNetworkTime(&nitz_epoch, &nitz_quarters)) {
      const uint32_t had = systemClockNowEpoch();
      const bool set     = systemClockSet(nitz_epoch, PROTO_TIME_SOURCE_NITZ);
      // An offset of 0 is what operators send when they do not fill it in.
      const bool zone = nitz_quarters != 0 && tz_source_set(nitz_quarters, TZ_SOURCE_NITZ);
      ESP_LOGI(TAG, "mobile network: epoch %" PRIu32 " (%s, clock had %" PRIu32 "), %d quarters (%s)", nitz_epoch,
               set ? "taken" : "not taken", had, nitz_quarters, zone ? "taken" : "no change");
      if (set || zone) {
        next_time = now;
      }
    }
    // The time zone by IP (E1.3): below NITZ and MANUAL in tz_source.
    int tz_quarters = 0;
    if (wifiManagerTakeTimeZone(&tz_quarters)) {
      if (tz_source_set(tz_quarters, TZ_SOURCE_IP)) {
        ESP_LOGI(TAG, "time zone by IP taken: %d quarters", tz_quarters);
        next_time = now;
      }
    }
    if (due(now, &next_time, kTimePeriodMs)) {
      systemClockKeepSave(); // survives a restart (PRB-80)
      send_time_to_hmi();
    }
    if (due(now, &next_baby, kBabyPeriodMs)) {
      babyTick(now);
    }
    if (due(now, &next_usage, UsageHours::kSavePeriodMs)) {
      usageSave();
    }
    const bool service_due = due(now, &next_service, kServicePeriodMs);
    if (s_service_requested || service_due) {
      s_service_requested = false;
      send_service_to_hmi();
    }
  }
}

} // namespace

void CommunicationHost_Init(const DeviceSettings &settings)
{
  s_applied       = settings;
  // After a reset that restores, the settings say which controls were
  // running. The temperature control is resumed (hmiResumeCommand() below,
  // and CTRL,STATE says so with act = 1) and so is the phototherapy (B4,
  // further down): the humidity control stays off until the display orders
  // it. Left as read, it would run with the temperature control, unannounced,
  // and the humidity deviation would be watched with nothing regulating.
  s_applied.humidityControl = false;
  // What really runs, not what is stored: the first command of the display
  // that comes already on after a cold start opens the stabilisation window.
  s_applied.actuation = static_cast<uint8_t>(hmiResumedActuation(settings));
  s_serial_number = settings.serialNumber;
  s_service.load(s_kv);
  // Shown by the display as the version of the motherBoard. "DC-" tells it
  // apart from the version numbers of the current firmware.
  snprintf(s_fw_version, sizeof(s_fw_version), "DC-%.15s", esp_app_get_description()->version);
  hwTestInit(s_fw_version);

  // Before the first command of the display: everything off, in the stored
  // control mode (finding PRB-89; the current firmware echoes air mode).
  s_status.last_cmd = hmiColdStartCommand(settings);
  s_status.display_boots        = -1;
  s_status.display_last_reset   = -1;
  // A reset that restores: the temperature control that was running goes on,
  // and the display is told so from the first CTRL,STATE.
  if (hmiResumeCommand(settings, &s_status.last_cmd)) {
    s_status.has_cmd = true;
    ESP_LOGW(TAG, "resume after the reset: temperature control ON, %s, set point %.2f C",
             settings.controlMode ? "air" : "skin",
             static_cast<double>(settings.desiredControlTemperature));
  }
  // A cold start resumes nothing. If a therapy was stored as running, the
  // unit says so until somebody answers (finding PRB-78).
  if (hmiTherapyInterrupted(settings, storedSettingsReport().restoreState,
                            storedSettingsReport().photoDroppedOnColdBoot)) {
    s_interrupted = InterruptedNotice::ToDeclare;
    ESP_LOGE(TAG, "THE UNIT WENT OFF WITH A THERAPY RUNNING (stored actuation %u, phototherapy %d): "
                  "nothing is resumed after a cold start, the alarm will say so",
             static_cast<unsigned>(settings.actuation),
             storedSettingsReport().photoDroppedOnColdBoot ? 1 : 0);
  }
  // The phototherapy goes on too, with what was left of its timer. Not after
  // a cold start: the settings come with it off then (EEPROM.cpp:503-506 of
  // the current firmware). The lamp itself starts from off, with its settling
  // time, once the fan is running.
  uint8_t timer_stored = 0;
  s_photo_timer_stored =
      s_kv.getU8(settings_keys::NS_PHOTO, settings_keys::KEY_PHOTO_TIMER_ACTIVE, &timer_stored) ==
          KvStatus::Ok &&
      timer_stored != 0;
  if (settings.phototherapy) {
    s_status.last_cmd.phototherapyMode      = 1;
    s_status.last_cmd.photoMinutesRemaining = settings.restorePhotoMinutes;
    s_status.has_cmd                        = true;
    s_persisted.phototherapy                = 1; // it is what is stored
    s_photo_timer.restore(settings.restorePhotoMinutes, esp_log_timestamp());
    if (settings.restorePhotoMinutes > 0) {
      ESP_LOGW(TAG, "resume after the reset: phototherapy ON, %d min left of its timer",
               static_cast<int>(settings.restorePhotoMinutes));
    } else {
      ESP_LOGW(TAG, "resume after the reset: phototherapy ON, no timer");
    }
  }
  publishApplied();

  s_inject = xQueueCreate(kInjectQueueLen, kLineMax);

  uart_config_t cfg = {};
  cfg.baud_rate     = PROTO_UART_BAUD;
  cfg.data_bits     = UART_DATA_8_BITS;
  cfg.parity        = UART_PARITY_DISABLE;
  cfg.stop_bits     = UART_STOP_BITS_1;
  cfg.flow_ctrl     = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk    = UART_SCLK_DEFAULT;
  esp_err_t err     = (s_inject != nullptr) ? ESP_OK : ESP_ERR_NO_MEM;
  if (err == ESP_OK) {
    err = uart_driver_install(kUart, kUartRxBytes, 0, 0, nullptr, 0);
  }
  if (err == ESP_OK) {
    err = uart_param_config(kUart, &cfg);
  }
  if (err == ESP_OK) {
    err = uart_set_pin(kUart, UART_MB_TX_PIN, UART_MB_RX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "link with the display not available: %s", esp_err_to_name(err));
    return;
  }
  if (xTaskCreate(Communication_Task, "comm", kStackBytes, nullptr, kPriority, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "communication task not started");
  }
}

HmiLinkStatus CommunicationHost_Status(void)
{
  const uint32_t now = esp_log_timestamp();
  portENTER_CRITICAL(&s_mux);
  // Finding PRB-134: the stamp of a display that went silent for good is not
  // left to grow until the 32-bit clock wraps and the silence looks short.
  s_last_line_ms       = alarmStampKeptPast(s_last_line_ms, now);
  HmiLinkStatus status = s_status;
  const uint32_t last  = s_last_line_ms;
  portEXIT_CRITICAL(&s_mux);
  // A line stamped after `now` was taken is a silence of 0, not of 49.7 days.
  status.silence_ms   = status.ever_seen ? alarmStampAgeMs(last, now) : 0;
  status.last_line_ms = status.ever_seen ? last : 0;
  status.alive      = status.ever_seen && status.silence_ms <= PROTO_HMI_LINK_TIMEOUT_MS;
  return status;
}

bool CommunicationHost_HmiAlive(uint32_t max_silence_ms)
{
  const HmiLinkStatus status = CommunicationHost_Status();
  return !status.ever_seen || status.silence_ms <= max_silence_ms;
}

bool CommunicationHost_BenchStall(void)
{
  ESP_LOGW(TAG, "bench: the communication task stops feeding the task watchdog");
  s_bench_stall = true;
  return true;
}

void CommunicationHost_RequestHmiRestart(void)
{
  s_hmi_restart_acked   = false;
  s_hmi_restart_request = true;
}

bool CommunicationHost_HmiRestartAcked(void) { return s_hmi_restart_acked; }

bool CommunicationHost_InjectLine(const char *line)
{
  char buf[kLineMax];
  const size_t n = strnlen(line, sizeof(buf));
  if (s_inject == nullptr || n == 0 || n >= sizeof(buf) || strchr(line, '\n') != nullptr) {
    return false;
  }
  memcpy(buf, line, n + 1);
  if (xQueueSend(s_inject, buf, 0) != pdTRUE) {
    return false;
  }
  count(&HmiLinkStatus::rx_injected);
  return true;
}
