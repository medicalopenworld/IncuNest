#include "modules/baby/baby_module.h"

#include <cstdio>
#include <new>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "modules/baby/baby_files.h"
#include "nvs_kv_store.h"
#include "system/system_clock.h"

namespace {

const char *TAG = "BABY";

constexpr int kWipeCode = 1234;

void noSend(const char *) {}

NvsKvStore s_kv;
LittleFsBabyFs s_fs;
BabyStore s_store(s_kv, s_fs, systemClockNowEpoch);
// Rebuilt in babyModuleInit() with the real send function.
BabySession *s_session = nullptr;
alignas(BabySession) uint8_t s_session_mem[sizeof(BabySession)];

// What other tasks may read (the bench).
struct Status {
  bool ready;
  BabyFilesInfo files;
  uint32_t next_seq;
  uint32_t active_seq;
  uint32_t wizard_seq;
  uint8_t slots_used;
  uint32_t slot_seq[BABY_ACTIVE_SLOTS];
  int archived_curves;
  uint32_t archived_bytes;
  BabyStoreStats stats;
  uint32_t minutes_credited;
  uint32_t minutes_lost;
  uint32_t ctrl_off_seq; // the baby watched with the temperature control off
  bool ctrl_off_due;     // and the 15 minutes are over
  uint32_t lines;      // profile lines handled
  uint32_t malformed;  // of those, dropped as malformed
  uint32_t wipes;
  uint32_t stack_free; // least free stack of the communication task, bytes
};

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
Status s_status    = {};
volatile bool s_wipe_requested = false;

// Owned by the communication task.
uint32_t s_lines = 0, s_malformed = 0, s_wipes = 0;
BabyStoreStats s_logged = {};
BabyFilesInfo s_files   = {};

// files: read the used space again. It walks the whole filesystem, so only
// after something was written, never once a second.
void publish(bool files)
{
  if (files) {
    s_files = babyFilesInfo();
  }
  Status st   = {};
  st.ready    = s_session != nullptr;
  st.files    = s_files;
  st.next_seq = s_store.nextSeq();
  st.active_seq = s_store.activeSeq();
  st.wizard_seq = st.ready ? s_session->wizardSeq() : 0;
  BabyProfile slots[BABY_ACTIVE_SLOTS];
  s_store.getSlots(slots);
  for (int i = 0; i < BABY_ACTIVE_SLOTS; i++) {
    st.slot_seq[i] = slots[i].slotUsed ? slots[i].seq : 0;
    st.slots_used += slots[i].slotUsed ? 1 : 0;
  }
  st.archived_curves  = s_store.archivedCurves();
  st.archived_bytes   = s_store.archivedBytes();
  st.stats            = s_store.stats();
  st.minutes_credited = st.ready ? s_session->minutesCredited() : 0;
  st.minutes_lost     = st.ready ? s_session->minutesLost() : 0;
  st.ctrl_off_seq     = st.ready ? s_session->controlOffSeq() : 0;
  st.ctrl_off_due     = st.ready && s_session->controlOffDue();
  st.lines            = s_lines;
  st.malformed        = s_malformed;
  st.wipes            = s_wipes;
  st.stack_free       = uxTaskGetStackHighWaterMark(nullptr) * sizeof(StackType_t);
  portENTER_CRITICAL(&s_mux);
  s_status = st;
  portEXIT_CRITICAL(&s_mux);
}

// The store only counts what goes wrong: it is said here, once per change.
void logStats(void)
{
  const BabyStoreStats &now = s_store.stats();
  if (now.kv_errors != s_logged.kv_errors) {
    ESP_LOGE(TAG, "a baby profile could NOT be written to NVS (%lu failures since start-up)",
             static_cast<unsigned long>(now.kv_errors));
  }
  if (now.fs_errors != s_logged.fs_errors) {
    ESP_LOGE(TAG, "a file of the baby history could NOT be read or written (%lu failures since "
                  "start-up)",
             static_cast<unsigned long>(now.fs_errors));
  }
  if (now.slots_reset != s_logged.slots_reset) {
    ESP_LOGE(TAG, "%lu stored baby profile(s) of another layout: started empty",
             static_cast<unsigned long>(now.slots_reset));
  }
  if (now.history_resets != s_logged.history_resets) {
    ESP_LOGE(TAG, "the baby history was of another layout: dropped, with its weight curves");
  }
  if (now.budget_evictions != s_logged.budget_evictions) {
    ESP_LOGW(TAG, "weight archive full: the oldest curve was deleted (%lu since start-up)",
             static_cast<unsigned long>(now.budget_evictions));
  }
  if (now.cloud_dropped != s_logged.cloud_dropped) {
    ESP_LOGW(TAG, "baby events for the cloud dropped, queue full (%lu since start-up)",
             static_cast<unsigned long>(now.cloud_dropped));
  }
  if (now.bad_headers != s_logged.bad_headers) {
    ESP_LOGE(TAG, "a baby file with a damaged header was not used (%lu since start-up)",
             static_cast<unsigned long>(now.bad_headers));
  }
  if (now.repaired != s_logged.repaired) {
    ESP_LOGW(TAG, "%lu baby profile(s) left half archived by a reset: put back in their slot",
             static_cast<unsigned long>(now.repaired));
  }
  s_logged = now;
}

const char *msgName(BabyProtoMsgType t)
{
  switch (t) {
  case BABY_MSG_LIST_REQ:
    return "list";
  case BABY_MSG_NEW:
    return "new";
  case BABY_MSG_SELECT:
    return "select";
  case BABY_MSG_WEIGHT:
    return "weight";
  case BABY_MSG_AGE_MANUAL:
    return "age";
  case BABY_MSG_DISCHARGE:
    return "discharge";
  case BABY_MSG_KANGAROO:
    return "kangaroo";
  case BABY_MSG_HISTORY_REQ:
    return "history";
  case BABY_MSG_WEIGHT_HISTORY_REQ:
    return "weight history";
  case BABY_MSG_SEX:
    return "sex";
  default:
    return "?";
  }
}

} // namespace

void babyModuleInit(BabySession::SendFn send, bool therapyResumed)
{
  babyFilesMount();
  s_store.init();
  s_session = new (s_session_mem) BabySession(s_store, send != nullptr ? send : noSend);
  s_session->begin(therapyResumed);
  ESP_LOGI(TAG, "profiles loaded: next seq %lu, baby in charge %lu, %d archived weight curve(s)",
           static_cast<unsigned long>(s_store.nextSeq()),
           static_cast<unsigned long>(s_store.activeSeq()), s_store.archivedCurves());
  logStats();
  publish(true);
}

BabyLineResult babyModuleHandleLine(const char *line)
{
  if (s_session == nullptr) {
    return BabyLineResult{BABY_MSG_NONE, 0, false, false, false};
  }
  const BabyLineResult res = s_session->handleLine(line);
  s_lines++;
  const bool reads_only = res.type == BABY_MSG_LIST_REQ || res.type == BABY_MSG_HISTORY_REQ ||
                          res.type == BABY_MSG_WEIGHT_HISTORY_REQ;
  if (res.type == BABY_MSG_NONE) {
    s_malformed++;
    ESP_LOGW(TAG, "profile line of the display malformed: dropped whole");
  } else if (!reads_only) {
    // What changes something is logged, by seq: never a name.
    ESP_LOGI(TAG, "%s, seq %lu: %s", msgName(res.type), static_cast<unsigned long>(res.seq),
             res.ok ? "done" : "NOT done");
  }
  logStats();
  publish(res.type != BABY_MSG_NONE && !reads_only);
  return res;
}

void babyModuleOnCommand(bool anyTherapyOrdered)
{
  if (s_session == nullptr) {
    return;
  }
  const uint32_t before = s_store.activeSeq();
  s_session->onCommand(anyTherapyOrdered);
  if (s_store.activeSeq() != before) {
    ESP_LOGI(TAG, "baby in charge: %lu", static_cast<unsigned long>(s_store.activeSeq()));
    logStats();
    publish(false);
  }
}

void babyModuleTick(bool photoExposure, bool thermoOn, bool humidityOn, uint32_t nowMs)
{
  if (s_session == nullptr) {
    return;
  }
  bool wiped = false;
  if (s_wipe_requested) {
    s_wipe_requested = false;
    const int removed = s_store.wipeAll();
    s_session->forget();
    s_wipes++;
    wiped = true;
    ESP_LOGW(TAG, "bench: ALL baby data wiped (%d files removed)%s", removed,
             (photoExposure || thermoOn || humidityOn)
                 ? "; a therapy is running with nobody in charge"
                 : "");
  }
  const uint32_t credited = s_session->minutesCredited();
  const uint32_t lost     = s_session->minutesLost();
  const uint32_t watched = s_session->controlOffSeq();
  const bool due         = s_session->controlOffDue();
  s_session->account(photoExposure, thermoOn, humidityOn, nowMs);
  if (s_session->controlOffSeq() != watched || s_session->controlOffDue() != due) {
    if (s_session->controlOffDue()) {
      ESP_LOGW(TAG, "THE TEMPERATURE CONTROL HAS BEEN OFF FOR %lu MIN for baby %lu, registered and "
                    "not out: the alarm will say so",
               static_cast<unsigned long>(kBabyControlOffDelayMs / 60000u),
               static_cast<unsigned long>(s_session->controlOffSeq()));
    } else if (s_session->controlOffSeq() != 0) {
      ESP_LOGI(TAG, "temperature control off for baby %lu: watched for %lu min",
               static_cast<unsigned long>(s_session->controlOffSeq()),
               static_cast<unsigned long>(kBabyControlOffDelayMs / 60000u));
    } else {
      ESP_LOGI(TAG, "temperature control off for baby %lu: the watch is over",
               static_cast<unsigned long>(watched));
    }
  }
  if (s_session->minutesCredited() != credited) {
    ESP_LOGI(TAG, "therapy minutes written: %lu since start-up",
             static_cast<unsigned long>(s_session->minutesCredited()));
  }
  if (s_session->minutesLost() != lost) {
    ESP_LOGW(TAG, "therapy minutes of a baby that is no longer in a slot: not written (%lu since "
                  "start-up)",
             static_cast<unsigned long>(s_session->minutesLost()));
  }
  logStats();
  publish(wiped);
}

uint32_t babyModuleActiveSeq(void)
{
  return s_store.activeSeq();
}

bool babyModuleControlOffDue(void)
{
  return s_session != nullptr && s_session->controlOffDue();
}

bool babyModuleRequestWipe(int code)
{
  if (code != kWipeCode) {
    return false;
  }
  s_wipe_requested = true;
  return true;
}

size_t babyModuleJson(char *buf, size_t len)
{
  portENTER_CRITICAL(&s_mux);
  const Status st = s_status;
  portEXIT_CRITICAL(&s_mux);
  const int n = snprintf(
      buf, len,
      "{\"ready\":%s,\"fs\":{\"mounted\":%s,\"formatted\":%s,\"total\":%lu,\"used\":%lu},"
      "\"next_seq\":%lu,\"active_seq\":%lu,\"wizard_seq\":%lu,\"slots_used\":%u,"
      "\"slots\":[%lu,%lu,%lu],\"archived_curves\":%d,\"archived_bytes\":%lu,"
      "\"lines\":%lu,\"malformed\":%lu,\"minutes_credited\":%lu,\"minutes_lost\":%lu,"
      "\"errors\":{\"kv\":%lu,\"fs\":%lu,\"slots_reset\":%lu,\"history_resets\":%lu,"
      "\"budget_evictions\":%lu,\"cloud_dropped\":%lu,\"bad_headers\":%lu,\"repaired\":%lu},"
      "\"archived\":%lu,\"wipes\":%lu,\"ctrl_off\":{\"seq\":%lu,\"due\":%s},"
      "\"comm_stack_free\":%lu}",
      st.ready ? "true" : "false", st.files.mounted ? "true" : "false",
      st.files.formatted ? "true" : "false", static_cast<unsigned long>(st.files.total_bytes),
      static_cast<unsigned long>(st.files.used_bytes), static_cast<unsigned long>(st.next_seq),
      static_cast<unsigned long>(st.active_seq), static_cast<unsigned long>(st.wizard_seq),
      static_cast<unsigned>(st.slots_used), static_cast<unsigned long>(st.slot_seq[0]),
      static_cast<unsigned long>(st.slot_seq[1]), static_cast<unsigned long>(st.slot_seq[2]),
      st.archived_curves, static_cast<unsigned long>(st.archived_bytes),
      static_cast<unsigned long>(st.lines), static_cast<unsigned long>(st.malformed),
      static_cast<unsigned long>(st.minutes_credited), static_cast<unsigned long>(st.minutes_lost),
      static_cast<unsigned long>(st.stats.kv_errors), static_cast<unsigned long>(st.stats.fs_errors),
      static_cast<unsigned long>(st.stats.slots_reset),
      static_cast<unsigned long>(st.stats.history_resets),
      static_cast<unsigned long>(st.stats.budget_evictions),
      static_cast<unsigned long>(st.stats.cloud_dropped),
      static_cast<unsigned long>(st.stats.bad_headers), static_cast<unsigned long>(st.stats.repaired),
      static_cast<unsigned long>(st.stats.archived),
      static_cast<unsigned long>(st.wipes), static_cast<unsigned long>(st.ctrl_off_seq),
      st.ctrl_off_due ? "true" : "false", static_cast<unsigned long>(st.stack_free));
  return (n > 0 && static_cast<size_t>(n) < len) ? static_cast<size_t>(n) : 0;
}
