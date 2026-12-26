/*
 * Link with the motherBoard (stage D1). Specification: protocol/CommTask.h.
 *
 * Structure:
 *   - one task ("comm") owns the UART: it cuts the stream into lines
 *     (DispLineReader), parses them (dispParse*), watches the link
 *     (DispLinkWatch), sends the pending command (DispCommandSender), the
 *     heartbeat and the alarm requests, and drives the display's own
 *     link-lost buzzer (DispLinkBuzzer -> stc8Buzzer());
 *   - everything another task may read or change lives in s_core, under one
 *     mutex (s_lock). The public functions only take that mutex for a copy
 *     or a call into the pure logic: they never touch the UART and never wait
 *     on it. The LVGL lock is never taken here (ARQ-LOCK-001): the screens
 *     read a copy (Communication_Snapshot()).
 *
 * Priority: above the user-interface task (decision A10 of the plan): the
 * link-lost signal and the reading of the UART must not wait for a busy
 * screen, or characters are lost (the current display loses them).
 */
#include "protocol/CommTask.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <fcntl.h>
#include <unistd.h>

#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "disp_line_reader.h"
#include "disp_link_buzzer.h"
#include "disp_link_watch.h"
#include "drivers/rtc_pcf8563.h"
#include "drivers/stc8.h"
#include "protocol.h"
#include "disp_time_entry.h"
#include "system/settings_store.h"
#include "tasks/UITask.h"

namespace {

const char *TAG = "COMM";

constexpr uart_port_t kUart = UART_NUM_0;
// 4 KB of ring: about 350 ms of the link at 115200 baud, so a link task held
// off by something of higher priority (WiFi) does not lose characters.
constexpr int kUartRxBytes     = 4096;
constexpr int kUartEventSlots  = 32;
constexpr TickType_t kRxWait   = pdMS_TO_TICKS(10);
constexpr size_t kChunkBytes   = 128;
// Measured on the bench through /debug/state (stack high-water mark).
constexpr uint32_t kStackBytes = 6144;
// Above the user-interface task (UITask.cpp) and below the WiFi and lwIP
// tasks of ESP-IDF (decision A10).
constexpr UBaseType_t kPriority = 6;

constexpr uint32_t kHeartbeatPeriodMs = 1000;
constexpr uint32_t kLogEveryMs        = 10000; // at most one log line per kind and period

constexpr int kAlarmRequestSlots = 8;
// Profile orders of the Babies screen: one at a time is waited for, a few
// may queue (an order and its follow-up).
constexpr int kProfileOrderSlots = 4;
constexpr size_t kProfileOrderLen = 64;
constexpr uint32_t kAgeUnknown   = UINT32_MAX; // age of something never received

// --- state shared with the other tasks (under s_lock) -----------------------

struct Core {
  DispLinkWatch watch;
  DispCommandSender sender;
  DispLinkBuzzer buzzer;

  bool state_known;
  bool state_seen; // a CTRL,STATE ever: not cleared when the link is lost
  uint32_t state_ms;
  DispState state;

  bool tel_known;
  uint32_t tel_ms;
  DispTel tel;

  bool duty_known;
  uint32_t duty_ms;
  DispDuty duty;

  bool net_known;
  uint8_t net_modem;

  DispAlarmTable alarms;

  // Pulse oximeter (stage D3). The waveform does not pass through here: it
  // goes to s_ppg, outside the lock.
  bool probe_known;
  uint32_t probe_ms;
  uint8_t probe;
  bool vit_known;
  uint32_t vit_ms;
  DispVit vit;

  // Answers to HMI,ALM_HISTORY_REQ and HMI,ALM_DESC_REQ (stage D2); each
  // count goes up with every answer, so a screen sees a new one.
  DispAlarmHistory history;
  uint32_t history_seq;
  DispAlarmDesc desc;
  uint32_t desc_seq;

  // Answers to the profile orders (stage D4); each count goes up with every
  // answer. They carry names: never logged (decision A8).
  DispProfileList profile_list;
  uint32_t profile_list_seq;
  DispProfileHistory profile_history;
  uint32_t profile_history_seq;
  DispWeightHistory weight_history;
  uint32_t weight_history_seq;
  uint32_t profile_ack;
  uint32_t profile_ack_seq;
  DispProfileRange profile_range;
  uint32_t profile_range_seq;

  BoardClock clock; // board_time_age_ms is filled in the snapshot
  uint32_t time_ms; // when clock.board_time arrived
  DispTimeRequest time_req; // HMI,SET_TIME waiting for its CTRL,TIME_ACK (D6)
  DispServiceData service;  // CTRL,SERVICE, and a DONE waiting for it (D6)
  bool service_wanted;      // a screen asked for a fresh report
  DispHwTest hw_test;       // the hardware test of the board (E1.5)

  BoardLinkCounters counters;
};

Core s_core;
DispPpgFifo s_ppg; // CTRL,PPG samples for the lock screen chart

// Bench only (POST /debug/act "vitsim <s>"): a made-up pulse oximeter for so
// many seconds, so that the lock screen can be tested without a probe. While
// it runs the real CTRL,PROBE / VIT / PPG of the board are dropped.
std::atomic<uint32_t> s_vitsim_until_ms{0};
std::atomic<bool> s_vitsim_start{false};
bool s_vitsim_active    = false; // task only
bool s_line_from_vitsim = false; // task only: the line being handled is made up
StaticSemaphore_t s_lock_buf;
SemaphoreHandle_t s_lock = nullptr;

// Alarm requests of the screens, sent by the task.
enum class AlarmRequestKind : uint8_t {
  Silence,    // HMI,ALM_SILENCE,<id>,<0|1>
  Reset,      // HMI,ALM_RESET,<id>
  HistoryReq, // HMI,ALM_HISTORY_REQ
  DescReq,    // HMI,ALM_DESC_REQ,<id>
  Test,       // HMI,ALM_TEST
};
struct AlarmRequest {
  AlarmRequestKind kind;
  int id;
  bool silence;
};

struct ProfileOrder {
  char line[kProfileOrderLen];
};
StaticQueue_t s_profile_orders_buf;
uint8_t s_profile_orders_storage[kProfileOrderSlots * sizeof(ProfileOrder)];
QueueHandle_t s_profile_orders = nullptr;
StaticQueue_t s_requests_buf;
uint8_t s_requests_storage[kAlarmRequestSlots * sizeof(AlarmRequest)];
QueueHandle_t s_requests = nullptr;

QueueHandle_t s_uart_events = nullptr;

// The line buffer (1.5 kB) is static, never on the stack of the task.
DispLineReader s_reader;

// RTC of this board: what the chip held at s_rtc_boot_ms, read once at start
// (before the task exists) and again each time the chip is written, and the
// word stored next to it. The chip is not read again to know its time: it is
// brought to now with the clock of the ESP32, whose drift against the crystal
// is seconds a month.
uint32_t s_rtc_epoch_boot = 0; // 0: nothing that can be trusted
uint32_t s_rtc_boot_ms    = 0;
RtcStoredTz s_rtc_tz      = {0, TZ_SOURCE_NONE, PROTO_TIME_SOURCE_NONE};
// Writing the chip (stage D6) is the work of the store task; one at a time,
// and after a failure not again for a while (a chip that is not there would
// otherwise be tried at every broadcast).
bool s_rtc_write_pending    = false;
bool s_rtc_write_held       = false;
uint32_t s_rtc_write_held_ms = 0;
constexpr uint32_t kRtcRetryMs = 60000;
// The language is sent again to a board that reports another one, at most
// this often (dispLanguageNeedsSync).
constexpr uint32_t kLangSyncMs = 1000;
// HMI,SERVICE_REQ while the service hours are not known (30 s in the
// current display, servicePollData).
constexpr uint32_t kServiceReqMs = 30000;

// Restarts of the display since it was powered on, for HMI,BOOT. Kept in RTC
// memory, which survives a software reset but not a power cut: the count of
// the current firmware lived in NVS (diag:boots), one flash write per start,
// and decision A7 of the plan retires it. 0 after a power-on.
constexpr uint32_t kBootMagic = 0x1DC0B007u;
RTC_NOINIT_ATTR uint32_t s_boot_magic;
RTC_NOINIT_ATTR uint32_t s_boot_count;

class Locked {
 public:
  Locked() { xSemaphoreTake(s_lock, portMAX_DELAY); }
  ~Locked() { xSemaphoreGive(s_lock); }
  Locked(const Locked &)            = delete;
  Locked &operator=(const Locked &) = delete;
};

uint32_t nowMs()
{
  // Wraps after 49 days; every difference below is taken modulo 2^32.
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

// Descriptor of the UART through the VFS, the path the log lines take too.
int s_uart_fd = -1;

// Writes one protocol line. The log goes to this UART as well, one character
// at a time under the write lock of the UART VFS for the whole log line; a
// line written with uart_write_bytes() does not take that lock and could fall
// in the middle of a log line, where the board would read it as noise (the
// provisional version did that). One write() through the VFS takes the same
// lock and keeps the line whole. Remaining case: a log line longer than the
// stdout buffer reaches the VFS in two writes, and a protocol line may fall
// between them; it is lost and sent again (heartbeat each second, command
// repeated until confirmed).
void sendLine(const char *line)
{
  const size_t len = strlen(line);
  if (s_uart_fd >= 0) {
    (void)write(s_uart_fd, line, len);
  } else {
    uart_write_bytes(kUart, line, len);
  }
}

// Logs at most once per kLogEveryMs for each *last_ms.
bool logDue(uint32_t *last_ms, uint32_t now)
{
  if (*last_ms != 0 && now - *last_ms < kLogEveryMs) {
    return false;
  }
  *last_ms = (now != 0) ? now : 1;
  return true;
}

// Only the name of the message is ever logged: some lines carry personal
// data (the name of a baby in the profile lines).
void logTag(const char *what, const char *line, uint32_t *last_ms, uint32_t now)
{
  if (!logDue(last_ms, now)) {
    return;
  }
  char tag[24];
  dispLineTag(line, tag, sizeof(tag));
  ESP_LOGW(TAG, "%s: %s", what, tag);
}

// --- reception --------------------------------------------------------------

// The board has broadcast its time: written to the RTC if it is worth it
// (rtcShouldWrite), by the store task. The triple of rtc_tz goes with it.
void maybeWriteRtc(const DispTime &t, uint32_t now)
{
  if (s_rtc_write_pending) {
    return;
  }
  if (s_rtc_write_held && now - s_rtc_write_held_ms < kRtcRetryMs) {
    return;
  }
  s_rtc_write_held        = false;
  const uint32_t chip_now = s_rtc_epoch_boot == 0 ? 0 : s_rtc_epoch_boot + (now - s_rtc_boot_ms) / 1000u;
  const auto src          = static_cast<Proto_TimeSource>(t.time_source);
  if (!rtcShouldWrite(t.epoch, src, chip_now, s_rtc_tz.src)) {
    return;
  }
  const RtcStoredTz tz = {static_cast<int8_t>(t.tz_quarters), static_cast<uint8_t>(t.tz_source), src};
  s_rtc_write_pending  = SettingsStore_QueueRtcWrite(t.epoch, now, tz);
}

// What became of the write queued above.
void takeRtcOutcome(uint32_t now)
{
  RtcWriteOutcome o;
  if (!SettingsStore_TakeRtcOutcome(&o)) {
    return;
  }
  s_rtc_write_pending = false;
  if (!o.chip_ok) {
    s_rtc_write_held    = true;
    s_rtc_write_held_ms = now;
    return;
  }
  s_rtc_epoch_boot = o.epoch;
  s_rtc_boot_ms    = o.at_ms;
  // Also when rtc_tz could not be stored: the chip does hold a time of this
  // rank now, and it must not be written again at every broadcast.
  s_rtc_tz = o.tz;
  Locked lock;
  s_core.clock.rtc_writes++;
}

// Offers the board the time the RTC kept, brought to now with the clock of
// the ESP32 so that the I2C bus is not used again for it.
void offerRtcTime(uint32_t now)
{
  if (s_rtc_epoch_boot == 0) {
    return;
  }
  const uint32_t epoch = s_rtc_epoch_boot + (now - s_rtc_boot_ms) / 1000u;
  char msg[48];
  // The time zone travels whole with the epoch; zeros mean "time, no zone".
  snprintf(msg, sizeof(msg), "HMI,RTC_TIME,%lu,%d,%u\n", static_cast<unsigned long>(epoch),
           static_cast<int>(s_rtc_tz.tzQuarters), static_cast<unsigned>(s_rtc_tz.tzSource));
  sendLine(msg);
  Locked lock;
  s_core.clock.seeds_sent++;
}

enum class LineKind : uint8_t {
  Noise, Malformed, Ignored, State, Tel, Duty, Net, Time, Alarm, History, Desc, Probe, Vit, Ppg,
  ProfileList, ProfileAck, ProfileRange, ProfileHistory, WeightHistory,
  TimeAck, Service, Ftest, FtestDone, FtestReject
};

// What one line said, parsed outside the lock.
struct Parsed {
  LineKind kind;
  union {
    DispState state;
    DispTel tel;
    DispDuty duty;
    uint8_t net;
    DispTime time;
    DispAlarm alarm;
    DispAlarmHistory history;
    DispAlarmDesc desc;
    uint8_t probe;
    DispVit vit;
    uint8_t ppg;
    DispProfileList profile_list;
    uint32_t profile_ack;
    DispProfileRange profile_range;
    DispProfileHistory profile_history;
    DispWeightHistory weight_history;
    int time_ack;
    ServiceReport service;
    FtestResult ftest;
    unsigned ftest_done[4];
    FtestReject ftest_reject;
  } u;
};

bool startsWith(const char *s, const char *prefix)
{
  return strncmp(s, prefix, strlen(prefix)) == 0;
}

void parseLine(const char *line, Parsed *p)
{
  if (!startsWith(line, "CTRL,")) {
    p->kind = LineKind::Noise;
    return;
  }
  bool ok = true;
  if (startsWith(line, "CTRL,PPG,")) { // first: 50 lines a second
    p->kind = LineKind::Ppg;
    ok      = dispParsePpg(line, &p->u.ppg);
  } else if (startsWith(line, "CTRL,VIT,")) {
    p->kind = LineKind::Vit;
    ok      = dispParseVit(line, &p->u.vit);
  } else if (startsWith(line, "CTRL,PROBE,")) {
    p->kind = LineKind::Probe;
    ok      = dispParseProbe(line, &p->u.probe);
  } else if (startsWith(line, "CTRL,STATE,")) {
    p->kind = LineKind::State;
    ok      = dispParseState(line, &p->u.state);
  } else if (startsWith(line, "CTRL,TEL,")) {
    p->kind = LineKind::Tel;
    ok      = dispParseTel(line, &p->u.tel);
  } else if (startsWith(line, "CTRL,DUTY,")) {
    p->kind = LineKind::Duty;
    ok      = dispParseDuty(line, &p->u.duty);
  } else if (startsWith(line, "CTRL,NET,")) {
    p->kind = LineKind::Net;
    ok      = dispParseNet(line, &p->u.net);
  } else if (startsWith(line, "CTRL,TIME_ACK,")) {
    p->kind = LineKind::TimeAck;
    ok      = dispParseTimeAck(line, &p->u.time_ack);
  } else if (startsWith(line, "CTRL,TIME,")) {
    p->kind = LineKind::Time;
    ok      = dispParseTime(line, &p->u.time);
  } else if (startsWith(line, "CTRL,ALM,")) {
    p->kind = LineKind::Alarm;
    ok      = dispParseAlarm(line, &p->u.alarm);
  } else if (startsWith(line, "CTRL,ALM_HISTORY,")) {
    p->kind = LineKind::History;
    ok      = dispParseAlarmHistory(line, &p->u.history);
  } else if (startsWith(line, "CTRL,ALM_DESC,")) {
    p->kind = LineKind::Desc;
    ok      = dispParseAlarmDesc(line, &p->u.desc);
  } else if (startsWith(line, "CTRL,PROFILE_LIST,")) {
    p->kind = LineKind::ProfileList;
    ok      = dispParseProfileList(line, &p->u.profile_list);
  } else if (startsWith(line, "CTRL,PROFILE_ACK,")) {
    p->kind = LineKind::ProfileAck;
    ok      = dispParseProfileAck(line, &p->u.profile_ack);
  } else if (startsWith(line, "CTRL,PROFILE_RANGE,")) {
    p->kind = LineKind::ProfileRange;
    ok      = dispParseProfileRange(line, &p->u.profile_range);
  } else if (startsWith(line, "CTRL,PROFILE_HISTORY,")) {
    p->kind = LineKind::ProfileHistory;
    ok      = dispParseProfileHistory(line, &p->u.profile_history);
  } else if (startsWith(line, "CTRL,WEIGHT_HISTORY,")) {
    p->kind = LineKind::WeightHistory;
    ok      = dispParseWeightHistory(line, &p->u.weight_history);
  } else if (startsWith(line, "CTRL,SERVICE,")) {
    p->kind = LineKind::Service;
    ok      = service_proto_parse_report(line, &p->u.service); // whole or not at all
  } else if (startsWith(line, "CTRL,FTEST,")) {
    p->kind = LineKind::Ftest;
    ok      = ftest_parse_result(line + 11, &p->u.ftest);
  } else if (startsWith(line, "CTRL,FTEST_DONE,")) {
    p->kind = LineKind::FtestDone;
    ok      = ftest_parse_done(line + 16, &p->u.ftest_done[0], &p->u.ftest_done[1], &p->u.ftest_done[2],
                               &p->u.ftest_done[3]);
  } else if (startsWith(line, "CTRL,FTEST_REJECT,")) {
    p->kind = LineKind::FtestReject;
    ok      = ftest_parse_reject(line + 18, &p->u.ftest_reject);
  } else {
    p->kind = LineKind::Ignored;
  }
  if (!ok) {
    p->kind = LineKind::Malformed;
  }
}

struct TaskLog {
  uint32_t malformed_ms = 0;
  uint32_t ignored_ms   = 0;
  uint32_t overflow_ms  = 0;
  uint32_t request_ms   = 0;
};

// Returns true for a CTRL,TIME without time: the board asks for a seed.
bool handleLine(const char *line, uint32_t now, TaskLog *log)
{
  // Remote restart asked from ThingsBoard (RPC "restart" to the board), as
  // the current firmware: the board has already checked that no therapy is
  // on, so nothing is decided here. The answer first, waited out on the UART
  // so that it leaves whole, then the restart; without it the board cuts the
  // power of the display after 3 s.
  if (strcmp(line, "CTRL,RESTART") == 0) {
    sendLine("HMI,RESTART_ACK\n");
    uart_wait_tx_done(kUart, pdMS_TO_TICKS(100));
    ESP_LOGW(TAG, "CTRL,RESTART: remote restart asked by the board");
    vTaskDelay(pdMS_TO_TICKS(100));
    esp_restart();
  }
  static Parsed p; // a union of a few hundred bytes: off the stack of the task
  parseLine(line, &p);
  if (s_vitsim_active && !s_line_from_vitsim &&
      (p.kind == LineKind::Probe || p.kind == LineKind::Vit || p.kind == LineKind::Ppg)) {
    return false; // the bench simulator owns the pulse oximeter now
  }

  bool board_has_no_time = false;
  {
    Locked lock;
    s_core.counters.rx_lines++;
    switch (p.kind) {
    case LineKind::Noise:
      // Log text of the board or a damaged line: counted, never logged.
      s_core.counters.rx_noise++;
      return false;
    case LineKind::Malformed:
      s_core.counters.rx_malformed++;
      break;
    case LineKind::Ignored:
      s_core.counters.rx_ignored++;
      break;
    case LineKind::State:
      // Only a CTRL,STATE keeps the link alive: it carries what the screens
      // show as current and the alarm bitmasks. A board that sends other
      // lines but no state for the timeout (its writer failing, e.g. "does
      // not fit: not sent") is a link that no longer delivers the alarm
      // conditions, and that is declared as lost (IEC 60601-1-8 6.11.2.2.1
      // b): the inability to receive ALARM CONDITIONS is a failure).
      s_core.state       = p.u.state;
      s_core.state_known = true;
      s_core.state_seen  = true;
      s_core.state_ms    = now;
      s_core.watch.line(now);
      break;
    case LineKind::Tel:
      s_core.tel       = p.u.tel;
      s_core.tel_known = true;
      s_core.tel_ms    = now;
      break;
    case LineKind::Duty:
      s_core.duty       = p.u.duty;
      s_core.duty_known = true;
      s_core.duty_ms    = now;
      break;
    case LineKind::Net:
      s_core.net_modem = p.u.net;
      s_core.net_known = true;
      break;
    case LineKind::Time:
      s_core.clock.board_time = p.u.time;
      s_core.clock.time_known = true;
      s_core.time_ms          = now;
      board_has_no_time       = (p.u.time.epoch == 0);
      break;
    case LineKind::Alarm:
      dispAlarmTableStore(&s_core.alarms, p.u.alarm);
      break;
    case LineKind::History:
      s_core.history = p.u.history;
      s_core.history_seq++;
      break;
    case LineKind::Desc:
      s_core.desc = p.u.desc;
      s_core.desc_seq++;
      break;
    case LineKind::Probe:
      s_core.probe       = p.u.probe;
      s_core.probe_known = true;
      s_core.probe_ms    = now;
      break;
    case LineKind::Vit:
      s_core.vit       = p.u.vit;
      s_core.vit_known = true;
      s_core.vit_ms    = now;
      break;
    case LineKind::Ppg:
      s_core.counters.rx_ppg++;
      break;
    case LineKind::ProfileList:
      s_core.profile_list = p.u.profile_list;
      s_core.profile_list_seq++;
      break;
    case LineKind::ProfileAck:
      s_core.profile_ack = p.u.profile_ack;
      s_core.profile_ack_seq++;
      break;
    case LineKind::ProfileRange:
      s_core.profile_range = p.u.profile_range; // for the wizard (D5)
      s_core.profile_range_seq++;
      break;
    case LineKind::ProfileHistory:
      s_core.profile_history = p.u.profile_history;
      s_core.profile_history_seq++;
      break;
    case LineKind::WeightHistory:
      s_core.weight_history = p.u.weight_history;
      s_core.weight_history_seq++;
      break;
    case LineKind::TimeAck:
      // Taken only by an order that waits for it (DispTimeRequest).
      s_core.time_req.onAck(p.u.time_ack);
      break;
    case LineKind::Service:
      s_core.service.apply(p.u.service);
      break;
    case LineKind::Ftest:
      s_core.hw_test.onResult(p.u.ftest, now);
      break;
    case LineKind::FtestDone:
      s_core.hw_test.onDone(p.u.ftest_done[0], p.u.ftest_done[1], p.u.ftest_done[2], p.u.ftest_done[3]);
      break;
    case LineKind::FtestReject:
      s_core.hw_test.onReject(p.u.ftest_reject);
      break;
    }
  }
  if (p.kind == LineKind::Time) {
    maybeWriteRtc(p.u.time, now);
  }
  if (p.kind == LineKind::Ppg) {
    s_ppg.push(p.u.ppg); // lock-free; a full queue counts the drop
  }
  // Only a valid CTRL,STATE is a sign of life (above); a malformed line may
  // be damage on the wire, not the board talking.
  if (p.kind == LineKind::Malformed) {
    logTag("line of the board malformed, dropped", line, &log->malformed_ms, now);
  } else if (p.kind == LineKind::Ignored) {
    logTag("line of the board not used in this stage", line, &log->ignored_ms, now);
  }
  return board_has_no_time;
}

// UART events: only the overflows matter. The ring or the FIFO filled up and
// bytes were lost: the line being read is damaged, so it and what is in the
// ring are dropped, and the reader starts again at the next end of line.
void drainUartEvents(uint32_t now, TaskLog *log)
{
  uart_event_t event;
  bool overflow = false;
  while (s_uart_events != nullptr && xQueueReceive(s_uart_events, &event, 0) == pdTRUE) {
    if (event.type == UART_FIFO_OVF || event.type == UART_BUFFER_FULL) {
      overflow = true;
    }
  }
  if (!overflow) {
    return;
  }
  uart_flush_input(kUart);
  xQueueReset(s_uart_events);
  s_reader.reset();
  {
    Locked lock;
    s_core.counters.uart_overflows++;
  }
  if (logDue(&log->overflow_ms, now)) {
    ESP_LOGW(TAG, "UART overflow: bytes of the board lost, half line dropped");
  }
}

void readUart(uint32_t now, TaskLog *log, bool *seed_wanted)
{
  uint8_t chunk[kChunkBytes];
  const int len = uart_read_bytes(kUart, chunk, sizeof(chunk), kRxWait);
  for (int i = 0; i < len; i++) {
    if (s_reader.push(static_cast<char>(chunk[i]))) {
      if (handleLine(s_reader.line(), now, log)) {
        *seed_wanted = true;
      }
    }
  }
  if (len > 0) {
    // Lines dropped for length are counted by the reader itself.
    Locked lock;
    s_core.counters.rx_too_long = s_reader.too_long();
  }
}

// The bench simulator of the pulse oximeter: a pleth-like wave at 140 bpm,
// 50 samples a second, CTRL,VIT once a second, CTRL,PROBE,2 at the start and
// CTRL,PROBE,4 (removed) at the end.
void benchVitals(uint32_t now, TaskLog *log)
{
  static uint32_t next_ppg_ms = 0, next_vit_ms = 0, t0 = 0;
  char line[40];
  auto feed = [&](const char *l) {
    s_line_from_vitsim = true;
    handleLine(l, now, log);
    s_line_from_vitsim = false;
  };
  if (s_vitsim_start.exchange(false)) {
    s_vitsim_active = true;
    t0 = next_ppg_ms = next_vit_ms = now;
    feed("CTRL,PROBE,2");
  }
  if (!s_vitsim_active) {
    return;
  }
  if (static_cast<int32_t>(now - s_vitsim_until_ms.load()) >= 0) {
    feed("CTRL,PROBE,4");
    s_vitsim_active = false;
    return;
  }
  while (static_cast<int32_t>(now - next_ppg_ms) >= 0) {
    const float period = 60000.0f / 140.0f;
    const float x      = fmodf(static_cast<float>(next_ppg_ms - t0), period) / period;
    const float a      = (x - 0.15f) / 0.07f;
    const float b      = (x - 0.45f) / 0.09f;
    const float v      = 40.0f + 170.0f * (expf(-a * a) + 0.35f * expf(-b * b));
    snprintf(line, sizeof(line), "CTRL,PPG,%d", static_cast<int>(v));
    feed(line);
    next_ppg_ms += 20;
  }
  if (static_cast<int32_t>(now - next_vit_ms) >= 0) {
    const unsigned hr = 138 + (now / 1000) % 5;
    snprintf(line, sizeof(line), "CTRL,VIT,%u,97,%.2f", hr, 1.25 + ((now / 1000) % 3) * 0.1);
    feed(line);
    next_vit_ms += 1000;
  }
}

// --- transmission -----------------------------------------------------------

void sendProfileOrders(bool state_known, uint32_t now, TaskLog *log)
{
  ProfileOrder o;
  while (xQueueReceive(s_profile_orders, &o, 0) == pdTRUE) {
    if (!state_known) {
      // As the alarm requests: nothing on a link whose state is not known.
      // The screen waits with a time limit and says so.
      if (logDue(&log->request_ms, now)) {
        ESP_LOGW(TAG, "profile order dropped: state of the board not known");
      }
      continue;
    }
    char msg[kProfileOrderLen + 2];
    snprintf(msg, sizeof(msg), "%s\n", o.line);
    sendLine(msg);
  }
}

void sendAlarmRequests(bool state_known, uint32_t now, TaskLog *log)
{
  AlarmRequest req;
  while (xQueueReceive(s_requests, &req, 0) == pdTRUE) {
    if (!state_known) {
      // Nothing goes to the board before its state is known (A4 of the plan):
      // the screen asked on a view of a link that is gone.
      if (logDue(&log->request_ms, now)) {
        ESP_LOGW(TAG, "alarm request dropped: state of the board not known");
      }
      continue;
    }
    char msg[40];
    switch (req.kind) {
      case AlarmRequestKind::Reset:
        snprintf(msg, sizeof(msg), "HMI,ALM_RESET,%d\n", req.id);
        break;
      case AlarmRequestKind::Silence:
        snprintf(msg, sizeof(msg), "HMI,ALM_SILENCE,%d,%d\n", req.id, req.silence ? 1 : 0);
        break;
      case AlarmRequestKind::HistoryReq:
        snprintf(msg, sizeof(msg), "HMI,ALM_HISTORY_REQ\n");
        break;
      case AlarmRequestKind::DescReq:
        snprintf(msg, sizeof(msg), "HMI,ALM_DESC_REQ,%d\n", req.id);
        break;
      case AlarmRequestKind::Test:
        snprintf(msg, sizeof(msg), "HMI,ALM_TEST\n");
        break;
    }
    sendLine(msg);
  }
}

bool due(uint32_t now, uint32_t *next, uint32_t period)
{
  if (static_cast<int32_t>(now - *next) < 0) {
    return false;
  }
  *next += period;
  if (static_cast<int32_t>(now - *next) >= 0) {
    *next = now + period; // fell behind: no burst to catch up
  }
  return true;
}

void sendBoot(void)
{
  char msg[40];
  snprintf(msg, sizeof(msg), "HMI,BOOT,%d,%lu\n", static_cast<int>(esp_reset_reason()),
           static_cast<unsigned long>(s_boot_count));
  sendLine(msg);
}

void Communication_Task(void *)
{
  TaskLog log;
  bool board_seen     = false;
  bool was_alive      = false;
  bool was_lost       = false;
  bool ui_ready_sent  = false;
  bool boot_sent      = false;
  uint32_t next_beat  = nowMs();
  // Not at once: HMI,UI_READY already brings the first report.
  uint32_t next_service_req = nowMs() + kServiceReqMs;
  uint32_t lang_sync_ms = nowMs() - kLangSyncMs;

  // The board may still be starting (on the V19 a restart of the board also
  // restarts this display): offered now and again each time the board says
  // it has no time.
  offerRtcTime(nowMs());

  // In the task watchdog: a link task that stops would leave the display
  // without its link-lost signal. Every turn is bounded (10 ms of UART wait,
  // one I2C write of at most 50 ms).
  const bool in_wdt = esp_task_wdt_add(nullptr) == ESP_OK;
  if (!in_wdt) {
    ESP_LOGE(TAG, "not in the task watchdog");
  }

  for (;;) {
    if (in_wdt) {
      esp_task_wdt_reset();
    }
    uint32_t now = nowMs();
    {
      // Before the lines of this turn: a gap since the last turn is time the
      // task did not listen, not silence of the board (DispLinkWatch).
      Locked lock;
      s_core.watch.poll(now);
    }
    drainUartEvents(now, &log);
    bool seed_wanted = false;
    readUart(now, &log, &seed_wanted);
    now = nowMs();
    benchVitals(now, &log);

    takeRtcOutcome(now);
    const int own_language = SettingsStore_Get().language;

    bool alive = false, lost = false, buzzer_on = false, state_known = false;
    bool ask_service = false;
    char command[DispCommandSender::kLineMax];
    command[0] = '\0';
    char lang_line[DispCommandSender::kLineMax];
    lang_line[0] = '\0';
    {
      Locked lock;
      s_core.watch.poll(now);
      s_core.time_req.poll(now);
      s_core.service.poll(now);
      s_core.hw_test.poll(now);
      alive = s_core.watch.alive(now);
      lost  = s_core.watch.lost(now);
      if (!alive) {
        // What was known belongs to a link that is gone: it must come again
        // before it is shown as current or used as the base of a command.
        // The alarm texts are kept: the rows come from the bitmasks of a new
        // state, and the board sends the texts again with it.
        s_core.state_known      = false;
        s_core.tel_known        = false;
        s_core.duty_known       = false;
        s_core.net_known        = false;
        s_core.clock.time_known = false;
        s_core.probe_known      = false;
        s_core.vit_known        = false;
        s_core.service.reset(); // hours of a board that is not heard
        s_core.hw_test.stop();  // the board ends it by itself 5 s after the last line
      }
      // The board reports by itself after HMI,UI_READY and every hour. It is
      // asked when a screen wants it fresh, and now and then while nothing
      // is known (a link that came back does not get a second UI_READY).
      if (s_core.state_known) {
        if (s_core.service_wanted) {
          s_core.service_wanted = false;
          next_service_req      = now + kServiceReqMs;
          ask_service           = true;
        } else if (!s_core.service.hasData() && due(now, &next_service_req, kServiceReqMs)) {
          ask_service = true;
        }
      }
      s_core.buzzer.update(lost, now);
      buzzer_on   = s_core.buzzer.on(now);
      state_known = s_core.state_known;
      const char *line = s_core.sender.poll(state_known ? &s_core.state : nullptr,
                                            now - s_core.state_ms, now);
      if (line != nullptr) {
        snprintf(command, sizeof(command), "%s", line);
        s_core.counters.tx_commands++;
      }
      // The language belongs to the display (its NVS); the board keeps a copy
      // in RAM for the alarm texts and loses it when it restarts. Sent again
      // while the board reports another one. Never while an order of the
      // operator is pending: this line is built on the last state, which does
      // not report that order yet, and would undo it.
      if (state_known && s_core.sender.status() != DispCommandSender::Status::Pending &&
          dispLanguageNeedsSync(&s_core.state, now - s_core.state_ms, own_language) &&
          now - lang_sync_ms >= kLangSyncMs) {
        DispIntent intent = {};
        intent.kind       = DispIntentKind::Language;
        intent.language   = own_language;
        if (dispBuildCommand(&s_core.state, now - s_core.state_ms, intent, lang_line,
                             sizeof(lang_line)) == DispBuild::Ok) {
          lang_sync_ms = now;
          s_core.counters.tx_language++;
        } else {
          lang_line[0] = '\0';
        }
      }
      if (!board_seen && s_core.watch.seen()) {
        board_seen = true;
      }
    }

    // The display's own link-lost signal: an auditory alarm signal of the
    // display itself (IEC 60601-1-8 6.3.3), because the board, which raises
    // ALARM_HMI_LINK_LOST on its side, may be the one that is dead. Pausable
    // for a time, never off (6.8, DispLinkBuzzer). Written only on a change.
    stc8Buzzer(buzzer_on);

    if (alive != was_alive) {
      if (alive) {
        ESP_LOGI(TAG, "board heard");
      } else {
        ESP_LOGW(TAG, "board silent");
      }
      was_alive = alive;
    }
    if (lost != was_lost) {
      if (lost) {
        ESP_LOGE(TAG, "link with the board LOST: own audible signal on");
      } else {
        ESP_LOGI(TAG, "link with the board back");
      }
      was_lost = lost;
    }

    if (board_seen && !boot_sent) {
      // At the first line of the board, not at start: a board still starting
      // would not hear it.
      sendBoot();
      boot_sent = true;
    }
    if (seed_wanted) {
      // One offer per broadcast received, never on our own: the board sets
      // the pace and decides what its time is.
      offerRtcTime(now);
    }
    // The profile orders before the command line: the wizard says which baby
    // a therapy is for (HMI,PROFILE_SELECT) and then switches it on, and the
    // board must read them in that order. The screen queues them in that
    // order, so the command can never be taken here without its SELECT.
    sendProfileOrders(state_known, now, &log);
    if (command[0] != '\0') {
      sendLine(command);
    }
    if (lang_line[0] != '\0') {
      sendLine(lang_line);
    }
    if (ask_service) {
      sendLine(SERVICE_PROTO_REQ_LINE);
    }
    sendAlarmRequests(state_known, now, &log);

    if (state_known && !ui_ready_sent && UI_IsReady()) {
      // Once, after the first state and with the screens up: the board then
      // sends what a display that has just started needs.
      sendLine("HMI,UI_READY\n");
      ui_ready_sent = true;
    }
    if (due(now, &next_beat, kHeartbeatPeriodMs)) {
      if (!state_known) {
        // Nothing known about the board: only ask. Never a command line built
        // from old or default values (A4 of the plan).
        sendLine("HMI,REQ,STATE\n");
      } else {
        char beat[32];
        snprintf(beat, sizeof(beat), "HMI,HB,%lu\n", static_cast<unsigned long>(UI_LoopCount()));
        sendLine(beat);
      }
      Locked lock;
      s_core.counters.tx_heartbeats++; // HMI,REQ,STATE is the heartbeat until then
    }
  }
}

} // namespace

void Communication_Start(void)
{
  if (s_lock != nullptr) {
    return; // already started
  }
  s_lock     = xSemaphoreCreateMutexStatic(&s_lock_buf);
  s_profile_orders = xQueueCreateStatic(kProfileOrderSlots, sizeof(ProfileOrder),
                                        s_profile_orders_storage, &s_profile_orders_buf);
  s_requests = xQueueCreateStatic(kAlarmRequestSlots, sizeof(AlarmRequest), s_requests_storage,
                                  &s_requests_buf);
  dispAlarmTableClear(&s_core.alarms);

  if (esp_reset_reason() == ESP_RST_POWERON || s_boot_magic != kBootMagic) {
    s_boot_magic = kBootMagic;
    s_boot_count = 0;
  } else {
    s_boot_count++;
  }

  // UART0 is already the console, at the baud rate of the protocol. With the
  // driver installed and the console routed through it, the log and the
  // protocol share one driver (see sendLine()).
  uart_config_t cfg = {};
  cfg.baud_rate     = PROTO_UART_BAUD;
  cfg.data_bits     = UART_DATA_8_BITS;
  cfg.parity        = UART_PARITY_DISABLE;
  cfg.stop_bits     = UART_STOP_BITS_1;
  cfg.flow_ctrl     = UART_HW_FLOWCTRL_DISABLE;
  cfg.source_clk    = UART_SCLK_DEFAULT;
  esp_err_t err =
      uart_driver_install(kUart, kUartRxBytes, 0, kUartEventSlots, &s_uart_events, 0);
  if (err == ESP_OK) {
    err = uart_param_config(kUart, &cfg);
  }
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "UART of the board not available: %s", esp_err_to_name(err));
    return;
  }
  uart_vfs_dev_use_driver(kUart);
  s_uart_fd = open("/dev/uart/0", O_WRONLY);
  if (s_uart_fd < 0) {
    ESP_LOGW(TAG, "UART VFS not available: lines written straight to the driver");
  }

  // The RTC is the only part of the unit that keeps the time with the power
  // off. Read once, here; a chip that is missing, has a flat cell or holds
  // something that cannot be trusted is not an error: the unit starts with
  // no date.
  s_rtc_tz           = SettingsStore_RtcTzAtBoot();
  uint32_t rtc_epoch = 0;
  if (rtcRead(&rtc_epoch)) {
    s_rtc_epoch_boot = rtc_epoch;
    s_rtc_boot_ms    = nowMs();
    ESP_LOGI(TAG, "RTC holds epoch %lu, stored time zone %d quarters (source %u)",
             static_cast<unsigned long>(rtc_epoch), static_cast<int>(s_rtc_tz.tzQuarters),
             static_cast<unsigned>(s_rtc_tz.tzSource));
  } else {
    ESP_LOGW(TAG, "RTC without a time that can be trusted");
  }
  {
    Locked lock;
    s_core.clock.rtc_epoch_boot = s_rtc_epoch_boot;
    // The boot grace of the link counts from here (DispLinkWatch).
    s_core.watch.start(nowMs());
  }
  if (xTaskCreate(Communication_Task, "comm", kStackBytes, nullptr, kPriority, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "communication task not started");
  }
}

void Communication_BenchVitals(uint32_t seconds)
{
  s_vitsim_until_ms.store(nowMs() + seconds * 1000u);
  s_vitsim_start.store(true);
}

bool Communication_BenchService(unsigned id, uint32_t hours, uint32_t threshold_h)
{
  if (s_lock == nullptr || id >= SVC_COUNT) {
    return false;
  }
  ServiceReport r = {};
  r.n             = 1;
  // Bench: a part never serviced, its life is the hours since the service.
  r.entry[0]      = ServiceEntry{static_cast<uint8_t>(id), hours, threshold_h, hours};
  Locked lock;
  s_core.service.apply(r);
  return true;
}

DispPpgFifo *Communication_PpgFifo(void)
{
  return &s_ppg;
}

void Communication_Snapshot(DispLinkSnapshot *out)
{
  if (out == nullptr) {
    return;
  }
  if (s_lock == nullptr) {
    memset(out, 0, sizeof(*out)); // no temporary: the snapshot is several kB
    out->state_age_ms = kAgeUnknown;
    out->tel_age_ms   = kAgeUnknown;
    out->duty_age_ms  = kAgeUnknown;
    out->probe_age_ms = kAgeUnknown;
    out->vit_age_ms   = kAgeUnknown;
    out->clock.board_time_age_ms = kAgeUnknown;
    return;
  }
  Locked lock;
  const uint32_t now = nowMs();
  out->alive         = s_core.watch.alive(now);
  out->lost          = s_core.watch.lost(now);
  out->silence_ms    = s_core.watch.silence_ms(now);

  // The last values are copied even when not known (flags false), never
  // zeroed: a screen must look at the flags, and the bench sees what came.
  out->state_known  = s_core.state_known;
  out->state_seen   = s_core.state_seen;
  out->state_age_ms = s_core.state_known ? now - s_core.state_ms : kAgeUnknown;
  out->state        = s_core.state;

  out->tel_known  = s_core.tel_known;
  out->tel_age_ms = s_core.tel_known ? now - s_core.tel_ms : kAgeUnknown;
  out->tel        = s_core.tel;

  out->duty_known  = s_core.duty_known;
  out->duty_age_ms = s_core.duty_known ? now - s_core.duty_ms : kAgeUnknown;
  out->duty        = s_core.duty;

  out->net_known = s_core.net_known;
  out->net_modem = s_core.net_modem;

  out->probe_known  = s_core.probe_known;
  out->probe_age_ms = s_core.probe_known ? now - s_core.probe_ms : kAgeUnknown;
  out->probe        = s_core.probe;
  out->vit_known    = s_core.vit_known;
  out->vit_age_ms   = s_core.vit_known ? now - s_core.vit_ms : kAgeUnknown;
  out->vit          = s_core.vit;
  out->ppg_dropped  = s_ppg.dropped();

  out->alarms      = s_core.alarms;
  out->history     = s_core.history;
  out->history_seq = s_core.history_seq;
  out->desc        = s_core.desc;
  out->desc_seq    = s_core.desc_seq;

  out->cmd_status = s_core.sender.status();
  out->cmd_intent = s_core.sender.intent();

  out->buzzer_paused        = s_core.buzzer.paused(now);
  out->buzzer_pause_left_ms = s_core.buzzer.pause_left_ms(now);

  out->clock = s_core.clock;
  out->clock.board_time_age_ms = s_core.clock.time_known ? now - s_core.time_ms : kAgeUnknown;
  out->time_req                = s_core.time_req.status();
  out->service                 = s_core.service;
  out->hw_test                 = s_core.hw_test;
  out->counters = s_core.counters;
}

DispBuild Communication_SubmitIntent(const DispIntent &intent)
{
  if (s_lock == nullptr) {
    return DispBuild::NoState;
  }
  Locked lock;
  const uint32_t now = nowMs();
  // Built on the newest state; the task sends it at its next turn (10 ms).
  return s_core.sender.submit(intent, s_core.state_known ? &s_core.state : nullptr,
                              now - s_core.state_ms, now);
}

void Communication_AcknowledgeIntent(void)
{
  if (s_lock == nullptr) {
    return;
  }
  Locked lock;
  s_core.sender.acknowledge();
}

namespace {

void queueAlarmRequest(const AlarmRequest &req)
{
  // Ids 1..ALARM_COUNT-1 only for the requests that carry one: HMI,ALM_RESET
  // with 0 would reset every latched alarm, which no single button of the
  // screen asks for.
  const bool has_id = req.kind == AlarmRequestKind::Silence || req.kind == AlarmRequestKind::Reset ||
                      req.kind == AlarmRequestKind::DescReq;
  if (s_requests == nullptr || (has_id && (req.id <= ALARM_NONE || req.id >= ALARM_COUNT))) {
    return;
  }
  if (xQueueSend(s_requests, &req, 0) != pdTRUE) {
    ESP_LOGW(TAG, "alarm request dropped: queue full");
  }
}

} // namespace

void Communication_SilenceAlarm(int id, bool silence)
{
  queueAlarmRequest(AlarmRequest{AlarmRequestKind::Silence, id, silence});
}

void Communication_ResetAlarm(int id)
{
  queueAlarmRequest(AlarmRequest{AlarmRequestKind::Reset, id, false});
}

void Communication_RequestAlarmHistory(void)
{
  queueAlarmRequest(AlarmRequest{AlarmRequestKind::HistoryReq, 0, false});
}

void Communication_RequestAlarmDesc(int id)
{
  queueAlarmRequest(AlarmRequest{AlarmRequestKind::DescReq, id, false});
}

void Communication_AlarmTest(void)
{
  queueAlarmRequest(AlarmRequest{AlarmRequestKind::Test, 0, false});
}

bool Communication_SetTime(const DispTimeFields &fields, int tz_quarters)
{
  char line[kProfileOrderLen];
  const int n = dispBuildSetTime(fields, tz_quarters, line, sizeof(line));
  if (s_lock == nullptr || n <= 0) {
    return false;
  }
  line[n - 1] = '\0'; // the order queue adds the end of line
  Locked lock;
  if (s_core.time_req.status() == DispTimeRequest::Status::Waiting) {
    return false;
  }
  // Same queue as the profile orders: sent in the order the screens asked.
  if (!Communication_SendProfileOrder(line)) {
    return false;
  }
  return s_core.time_req.start(nowMs());
}

bool Communication_ServiceDone(uint8_t id)
{
  char line[kProfileOrderLen];
  const int n = service_proto_build_done(line, sizeof(line), id);
  if (s_lock == nullptr || n <= 0) {
    return false;
  }
  line[n - 1] = '\0'; // the order queue adds the end of line
  Locked lock;
  // Only on a link whose state is known: the queue drops the order
  // otherwise, and the operator would wait for nothing.
  if (!s_core.state_known || s_core.service.done() == DispServiceData::Done::Waiting) {
    return false;
  }
  if (!Communication_SendProfileOrder(line)) {
    return false;
  }
  return s_core.service.startDone(id, nowMs());
}

namespace {

// HMI,FTEST,... through the queue of the orders (it adds the end of line).
bool sendFtest(const char *what)
{
  char line[kProfileOrderLen];
  snprintf(line, sizeof(line), "HMI,FTEST,%s", what);
  return Communication_SendProfileOrder(line);
}

} // namespace

bool Communication_HwTestStart(void)
{
  if (s_lock == nullptr) {
    return false;
  }
  Locked lock;
  if (!s_core.state_known || !sendFtest("START")) {
    return false;
  }
  s_core.hw_test.start(nowMs());
  return true;
}

void Communication_HwTestAbort(void)
{
  if (s_lock == nullptr) {
    return;
  }
  Locked lock;
  const DispHwTest::Phase ph = s_core.hw_test.phase();
  if (ph == DispHwTest::Phase::Waiting || ph == DispHwTest::Phase::Running) {
    sendFtest("ABORT");
  }
  s_core.hw_test.close();
}

void Communication_HwTestConfirm(bool ok)
{
  if (s_lock == nullptr) {
    return;
  }
  Locked lock;
  const unsigned id = s_core.hw_test.confirmId();
  if (id == FTEST_ID_NONE) {
    return;
  }
  char what[24];
  snprintf(what, sizeof(what), "CONFIRM,%u,%d", id, ok ? 1 : 0);
  if (sendFtest(what)) {
    s_core.hw_test.confirmed();
  }
}

void Communication_AcknowledgeService(void)
{
  if (s_lock == nullptr) {
    return;
  }
  Locked lock;
  s_core.service.acknowledgeDone();
}

void Communication_RequestService(void)
{
  if (s_lock == nullptr) {
    return;
  }
  Locked lock;
  s_core.service_wanted = true;
}

void Communication_AcknowledgeTime(void)
{
  if (s_lock == nullptr) {
    return;
  }
  Locked lock;
  s_core.time_req.acknowledge();
}

bool Communication_SendProfileOrder(const char *line)
{
  ProfileOrder o;
  if (s_profile_orders == nullptr || line == nullptr || strlen(line) >= sizeof(o.line)) {
    return false;
  }
  strcpy(o.line, line);
  return xQueueSend(s_profile_orders, &o, 0) == pdTRUE;
}

void Communication_ProfileReplies(DispProfileReplies *out)
{
  if (s_lock == nullptr || out == nullptr) {
    return;
  }
  Locked lock;
  out->list_seq    = s_core.profile_list_seq;
  out->history_seq = s_core.profile_history_seq;
  out->weight_seq  = s_core.weight_history_seq;
  out->ack_seq     = s_core.profile_ack_seq;
  out->ack         = s_core.profile_ack;
  out->range_seq   = s_core.profile_range_seq;
}

void Communication_ProfileList(DispProfileList *out)
{
  if (s_lock == nullptr || out == nullptr) {
    return;
  }
  Locked lock;
  *out = s_core.profile_list;
}

void Communication_ProfileRange(DispProfileRange *out)
{
  if (s_lock == nullptr || out == nullptr) {
    return;
  }
  Locked lock;
  *out = s_core.profile_range;
}

void Communication_ProfileHistory(DispProfileHistory *out)
{
  if (s_lock == nullptr || out == nullptr) {
    return;
  }
  Locked lock;
  *out = s_core.profile_history;
}

void Communication_WeightHistory(DispWeightHistory *out)
{
  if (s_lock == nullptr || out == nullptr) {
    return;
  }
  Locked lock;
  *out = s_core.weight_history;
}

void Communication_PauseLinkBuzzer(void)
{
  if (s_lock == nullptr) {
    return;
  }
  Locked lock;
  s_core.buzzer.pause(nowMs());
}
