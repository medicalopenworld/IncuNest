// Before settings_store.h, which reads protocol.h (see disp_rtc.h).
#include "control_types.h" // NUM_LANGUAGES

#include "system/settings_store.h"

#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"

#include "drivers/rtc_pcf8563.h"
#include "nvs_kv_store.h"

namespace {

const char *TAG = "STORE";

// Below the user interface and the link: writing can always wait.
constexpr UBaseType_t kTaskPriority = 2;
constexpr uint32_t kTaskStack       = 4096;
constexpr UBaseType_t kQueueLen     = 8;

struct Job {
  enum class Kind : uint8_t { Setting, Rtc } kind;
  DispSettingKey key; // Setting
  uint8_t value;
  uint8_t previous;
  uint32_t epoch;     // Rtc
  uint32_t at_ms;
  RtcStoredTz tz;
};

NvsKvStore s_kv;
QueueHandle_t s_queue = nullptr;

// Everything below is shared between tasks, under s_mux (short copies only).
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
DispSettings s_settings = {kDispLangDefault, kDispHumEnDefault != 0, kDispSvcEnDefault != 0};
RtcStoredTz s_rtc_tz_boot = {0, TZ_SOURCE_NONE, PROTO_TIME_SOURCE_NONE};
SettingsStoreStatus s_status = {};
RtcWriteOutcome s_outcome = {};
bool s_outcome_ready      = false;

uint32_t nowMs()
{
  return static_cast<uint32_t>(esp_timer_get_time() / 1000);
}

uint8_t *fieldOf(DispSettings &s, DispSettingKey key, uint8_t *as_u8)
{
  // The three settings as u8, for the generic code below.
  switch (key) {
  case DispSettingKey::Language:
    *as_u8 = s.language;
    break;
  case DispSettingKey::HumidityEnabled:
    *as_u8 = s.humidity_enabled ? 1 : 0;
    break;
  case DispSettingKey::ServiceReminder:
    *as_u8 = s.service_reminder ? 1 : 0;
    break;
  }
  return as_u8;
}

void assign(DispSettings &s, DispSettingKey key, uint8_t value)
{
  switch (key) {
  case DispSettingKey::Language:
    s.language = value;
    break;
  case DispSettingKey::HumidityEnabled:
    s.humidity_enabled = value != 0;
    break;
  case DispSettingKey::ServiceReminder:
    s.service_reminder = value != 0;
    break;
  }
}

void doSetting(const Job &job)
{
  const bool ok = dispSettingsStore(s_kv, job.key, job.value) == KvStatus::Ok;
  taskENTER_CRITICAL(&s_mux);
  s_status.writes++;
  if (!ok) {
    s_status.failures++;
    // Back to what it was, unless the operator has changed it again since.
    uint8_t current = 0;
    fieldOf(s_settings, job.key, &current);
    if (current == job.value) {
      assign(s_settings, job.key, job.previous);
    }
  }
  taskEXIT_CRITICAL(&s_mux);
  if (!ok) {
    ESP_LOGE(TAG, "setting %d not stored", static_cast<int>(job.key));
  }
}

void doRtc(const Job &job)
{
  RtcWriteOutcome out = {};
  out.tz    = job.tz;
  out.at_ms = nowMs();
  // The time moves on while the job waits: the chip gets the time of now.
  out.epoch   = job.epoch + (out.at_ms - job.at_ms) / 1000u;
  out.chip_ok = rtcWrite(out.epoch);
  if (out.chip_ok) {
    out.tz_ok = s_kv.setU32(kDispNsCfg, kDispKeyRtcTz, rtcStorePack(&job.tz)) == KvStatus::Ok;
  }
  taskENTER_CRITICAL(&s_mux);
  if (out.chip_ok) {
    s_status.rtc_writes++;
    s_status.writes++;
    if (!out.tz_ok) {
      s_status.failures++;
    }
  } else {
    s_status.rtc_errors++;
  }
  s_outcome       = out;
  s_outcome_ready = true;
  taskEXIT_CRITICAL(&s_mux);
  if (out.chip_ok) {
    ESP_LOGI(TAG, "RTC written, epoch %lu, source %d%s", static_cast<unsigned long>(out.epoch),
             static_cast<int>(job.tz.src), out.tz_ok ? "" : " (rtc_tz NOT stored)");
  } else {
    ESP_LOGW(TAG, "RTC write failed");
  }
}

void storeTask(void *)
{
  Job job;
  for (;;) {
    if (xQueueReceive(s_queue, &job, portMAX_DELAY) != pdTRUE) {
      continue;
    }
    const uint32_t t0 = nowMs();
    if (job.kind == Job::Kind::Setting) {
      doSetting(job);
    } else {
      doRtc(job);
    }
    const uint32_t took = nowMs() - t0;
    taskENTER_CRITICAL(&s_mux);
    if (took > s_status.max_write_ms) {
      s_status.max_write_ms = took;
    }
    taskEXIT_CRITICAL(&s_mux);
  }
}

} // namespace

void SettingsStore_Load(void)
{
  // ESP_ERR_NVS_NO_FREE_PAGES and a new version are NOT answered by erasing:
  // the partition holds the settings of the unit and the WiFi of the current
  // firmware. Without NVS the display works on its defaults.
  const esp_err_t err = nvs_flash_init();
  if (err != ESP_OK) {
    ESP_LOGE(TAG, "NVS not available (%s): defaults, nothing will be stored", esp_err_to_name(err));
    return;
  }
  const DispSettingsLoad load = dispSettingsLoad(s_kv);
  RtcStoredTz tz              = {0, TZ_SOURCE_NONE, PROTO_TIME_SOURCE_NONE};
  uint32_t word               = kRtcStoreEmpty;
  if (s_kv.getU32(kDispNsCfg, kDispKeyRtcTz, &word) == KvStatus::Ok) {
    rtcStoreUnpack(word, &tz);
  }
  taskENTER_CRITICAL(&s_mux);
  s_settings           = load.settings;
  s_rtc_tz_boot        = tz;
  s_status.nvs_ok      = true;
  s_status.load_writes = load.writes;
  s_status.load_errors = load.write_errors;
  taskEXIT_CRITICAL(&s_mux);
  ESP_LOGI(TAG, "language %u, humidity control %d, service reminder %d (%d keys written)",
           static_cast<unsigned>(load.settings.language), load.settings.humidity_enabled ? 1 : 0,
           load.settings.service_reminder ? 1 : 0, load.writes);
}

void SettingsStore_Start(void)
{
  if (s_queue != nullptr) {
    return;
  }
  s_queue = xQueueCreate(kQueueLen, sizeof(Job));
  if (s_queue == nullptr ||
      xTaskCreate(storeTask, "store", kTaskStack, nullptr, kTaskPriority, nullptr) != pdPASS) {
    ESP_LOGE(TAG, "no writing task: settings will not be stored");
    if (s_queue != nullptr) {
      vQueueDelete(s_queue);
      s_queue = nullptr;
    }
  }
}

DispSettings SettingsStore_Get(void)
{
  taskENTER_CRITICAL(&s_mux);
  const DispSettings s = s_settings;
  taskEXIT_CRITICAL(&s_mux);
  return s;
}

bool SettingsStore_Set(DispSettingKey key, uint8_t value)
{
  if (key == DispSettingKey::Language) {
    if (value >= NUM_LANGUAGES) {
      return false;
    }
  } else {
    value = value != 0 ? 1 : 0;
  }
  taskENTER_CRITICAL(&s_mux);
  const bool nvs_ok = s_status.nvs_ok;
  uint8_t previous  = 0;
  fieldOf(s_settings, key, &previous);
  taskEXIT_CRITICAL(&s_mux);
  if (s_queue == nullptr || !nvs_ok) {
    return false;
  }
  if (previous == value) {
    return true;
  }
  Job job      = {};
  job.kind     = Job::Kind::Setting;
  job.key      = key;
  job.value    = value;
  job.previous = previous;
  // Queued first: a setting that cannot be stored is not applied.
  if (xQueueSend(s_queue, &job, 0) != pdTRUE) {
    return false;
  }
  taskENTER_CRITICAL(&s_mux);
  assign(s_settings, key, value);
  taskEXIT_CRITICAL(&s_mux);
  return true;
}

RtcStoredTz SettingsStore_RtcTzAtBoot(void)
{
  taskENTER_CRITICAL(&s_mux);
  const RtcStoredTz tz = s_rtc_tz_boot;
  taskEXIT_CRITICAL(&s_mux);
  return tz;
}

bool SettingsStore_QueueRtcWrite(uint32_t epoch, uint32_t at_ms, const RtcStoredTz &tz)
{
  if (s_queue == nullptr) {
    return false;
  }
  Job job   = {};
  job.kind  = Job::Kind::Rtc;
  job.epoch = epoch;
  job.at_ms = at_ms;
  job.tz    = tz;
  return xQueueSend(s_queue, &job, 0) == pdTRUE;
}

bool SettingsStore_TakeRtcOutcome(RtcWriteOutcome *out)
{
  taskENTER_CRITICAL(&s_mux);
  const bool ready = s_outcome_ready;
  if (ready && out != nullptr) {
    *out = s_outcome;
  }
  s_outcome_ready = false;
  taskEXIT_CRITICAL(&s_mux);
  return ready;
}

void SettingsStore_Status(SettingsStoreStatus *out)
{
  if (out == nullptr) {
    return;
  }
  taskENTER_CRITICAL(&s_mux);
  *out = s_status;
  taskEXIT_CRITICAL(&s_mux);
}

const char *SettingsStore_KeyType(const char *key, uint32_t *value)
{
  if (value != nullptr) {
    *value = 0;
  }
  nvs_handle_t nvs = 0;
  if (nvs_open(kDispNsCfg, NVS_READONLY, &nvs) != ESP_OK) {
    return "-";
  }
  nvs_type_t type  = NVS_TYPE_ANY;
  const char *name = "-";
  if (nvs_find_key(nvs, key, &type) == ESP_OK) {
    uint8_t u8   = 0;
    uint32_t u32 = 0;
    switch (type) {
    case NVS_TYPE_U8:
      name = "u8";
      if (nvs_get_u8(nvs, key, &u8) == ESP_OK && value != nullptr) {
        *value = u8;
      }
      break;
    case NVS_TYPE_U32:
      name = "u32";
      if (nvs_get_u32(nvs, key, &u32) == ESP_OK && value != nullptr) {
        *value = u32;
      }
      break;
    default:
      name = "other";
      break;
    }
  }
  nvs_close(nvs);
  return name;
}
