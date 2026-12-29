#include "crash_reporter.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "crash_report.h"
#include "esp_attr.h"
#include "esp_core_dump.h"
#include "esp_flash.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_task_wdt.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"

namespace {

const char *const TAG = "CRASH";

constexpr uint32_t kRingMagic = 0x43524153u; // "CRAS"
constexpr size_t kLineMax     = 128;         // longer log lines are cut in the copy only

RTC_NOINIT_ATTR uint32_t s_ring_magic;
RTC_NOINIT_ATTR uint32_t s_ring_head;
RTC_NOINIT_ATTR uint32_t s_ring_full;
RTC_NOINIT_ATTR uint32_t s_reboots;
RTC_NOINIT_ATTR char s_ring[kCrashRingSize];

// The report itself (without the whole log) is kept in RTC memory until the
// server confirms it: a restart that is not a crash (remote restart, update)
// before the board reaches ThingsBoard does not lose it.
constexpr uint32_t kKeptMagic = 0x4B455054u; // "KEPT"
struct KeptReport {
  uint32_t magic;
  uint32_t reboots;
  uint32_t has_dump;
  uint32_t dump_id; // last word of the core dump image (its checksum)
  char reason[12];
  char task[20];
  char bt[96];
  char tail[kCrashTailMax];
  char wdt[kCrashWdtMax]; // last: a report kept by an older image has none
};
RTC_NOINIT_ATTR KeptReport s_kept;

// What the task watchdog blamed, written in its interrupt just before the
// panic and read on the next start-up.
constexpr uint32_t kWdtMagic = 0x57445421u; // "WDT!"
RTC_NOINIT_ATTR uint32_t s_wdt_magic;
RTC_NOINIT_ATTR char s_wdt_kept[kCrashWdtMax];

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
vprintf_like_t s_next;

// The report of the last run, built once at start-up.
bool s_pending = false;
bool s_sent    = false;
bool s_has_dump = false;
uint32_t s_dump_id = 0;
char s_reason[12];
uint32_t s_last_reboots = 0;
char s_tail[kCrashTailMax];
char *s_full = nullptr; // kCrashFullMax, in PSRAM when there is
char s_task[20];
char s_bt[96];
char s_wdt[kCrashWdtMax];

// A string of the kept report is whole and clean (what crashTail and the
// core dump summary leave: printable ASCII, no quote or backslash). RTC
// memory that kept the magic through a brownout may hold anything else, and
// crashTelemetryJson does not escape: a broken message would be refused on
// every connection.
bool keptTextValid(const char *s, size_t n)
{
  for (size_t i = 0; i < n; i++) {
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c == '\0') {
      return true;
    }
    if (c < 0x20 || c > 0x7E || c == '"' || c == '\\') {
      return false;
    }
  }
  return false; // no end
}

bool keptValid(const KeptReport &k)
{
  return k.magic == kKeptMagic && k.has_dump <= 1 && k.reason[0] != '\0' &&
         keptTextValid(k.reason, sizeof(k.reason)) && keptTextValid(k.task, sizeof(k.task)) &&
         keptTextValid(k.bt, sizeof(k.bt)) && keptTextValid(k.tail, sizeof(k.tail));
}

const char *reasonName(esp_reset_reason_t r)
{
  switch (r) {
  case ESP_RST_PANIC:
    return "PANIC";
  case ESP_RST_INT_WDT:
    return "INT_WDT";
  case ESP_RST_TASK_WDT:
    return "TASK_WDT";
  case ESP_RST_WDT:
    return "WDT";
  case ESP_RST_BROWNOUT:
    return "BROWNOUT";
  default:
    return nullptr; // not a crash
  }
}

void ringPut(const char *data, size_t len)
{
  portENTER_CRITICAL_SAFE(&s_mux);
  for (size_t i = 0; i < len; i++) {
    s_ring[s_ring_head] = data[i];
    if (++s_ring_head >= kCrashRingSize) {
      s_ring_head = 0;
      s_ring_full = 1;
    }
  }
  portEXIT_CRITICAL_SAFE(&s_mux);
}

int logHook(const char *fmt, va_list args)
{
  char line[kLineMax];
  va_list copy;
  va_copy(copy, args);
  const int n = vsnprintf(line, sizeof(line), fmt, copy);
  va_end(copy);
  if (n >= static_cast<int>(sizeof(line))) {
    // A cut line keeps its end of line: without it the next line would be
    // glued to it, and dropped with it if the cut one is periodic noise.
    line[sizeof(line) - 2] = '\n';
    ringPut(line, sizeof(line) - 1);
  } else if (n > 0) {
    ringPut(line, static_cast<size_t>(n));
  }
  // A task can log between esp_log_set_vprintf and the store of s_next.
  const vprintf_like_t next = s_next;
  return (next != nullptr) ? next(fmt, args) : vprintf(fmt, args);
}

// Task and backtrace of the crash, from the core dump (empty if none could
// be read: a brownout writes none).
void readCoreDump()
{
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH // ELF, the only format in ESP-IDF 6
  // esp_core_dump_get_summary checks neither the size nor the checksum and
  // turns every error into ESP_FAIL (ESP-IDF 6.0.1): the image is checked
  // first. ESP_ERR_NOT_FOUND: blank partition, no dump.
  const esp_err_t check = esp_core_dump_image_check();
  if (check == ESP_ERR_INVALID_SIZE || check == ESP_ERR_INVALID_CRC) {
    // A dump that cannot be read is erased, as in the current firmware:
    // it is of no use and the next crash can then leave a good one.
    ESP_LOGW(TAG, "unreadable core dump (%s) erased: %s", esp_err_to_name(check),
             esp_err_to_name(esp_core_dump_image_erase()));
    return;
  }
  if (check != ESP_OK) {
    ESP_LOGW(TAG, "no core dump to read: %s", esp_err_to_name(check));
    return;
  }
  esp_core_dump_summary_t *sum = static_cast<esp_core_dump_summary_t *>(malloc(sizeof(esp_core_dump_summary_t)));
  if (sum == nullptr) {
    return;
  }
  const esp_err_t err = esp_core_dump_get_summary(sum);
  size_t addr = 0;
  size_t size = 0;
  if (err == ESP_OK && esp_core_dump_image_get(&addr, &size) == ESP_OK && size >= 4) {
    // The image ends in its checksum: it tells one dump from the next even
    // when the same fault repeats with the same backtrace.
    esp_flash_read(nullptr, &s_dump_id, addr + size - 4, sizeof(s_dump_id));
  }
  if (err == ESP_OK) {
    s_has_dump = true;
    snprintf(s_task, sizeof(s_task), "%.19s", sum->exc_task);
    size_t out = static_cast<size_t>(snprintf(s_bt, sizeof(s_bt), "pc=0x%08lx", static_cast<unsigned long>(sum->exc_pc)));
    for (uint32_t i = 0; i < sum->exc_bt_info.depth && out + 12 < sizeof(s_bt); i++) {
      out += static_cast<size_t>(snprintf(s_bt + out, sizeof(s_bt) - out, " 0x%08lx",
                                          static_cast<unsigned long>(sum->exc_bt_info.bt[i])));
    }
  } else {
    ESP_LOGW(TAG, "core dump summary not read: %s", esp_err_to_name(err));
  }
  free(sum);
#endif
}

void wdtPiece(void *opaque, const char *msg)
{
  crashWdtNotePiece(*static_cast<CrashWdtNote *>(opaque), msg);
}

} // namespace

// Called by ESP-IDF in the interrupt of the task watchdog, after it printed
// the blamed tasks and before the panic (finding PRB-137). The list is read
// without the lock of the watchdog, which ESP-IDF has just released: the
// unit restarts right after, whatever is read here.
extern "C" void esp_task_wdt_isr_user_handler(void)
{
  CrashWdtNote note;
  crashWdtNoteBegin(note);
  esp_task_wdt_print_triggered_tasks(wdtPiece, &note, nullptr);
  for (int cpu = 0; cpu < CONFIG_FREERTOS_NUMBER_OF_CORES; cpu++) {
    crashWdtNoteRunning(note, pcTaskGetName(xTaskGetCurrentTaskHandleForCore(cpu)));
  }
  memcpy(s_wdt_kept, note.text, sizeof(s_wdt_kept));
  s_wdt_magic = kWdtMagic;
}

void crashReporterInit()
{
  const esp_reset_reason_t reset = esp_reset_reason();
  const char *reason             = reasonName(reset);
  const bool ring_valid          = s_ring_magic == kRingMagic && s_ring_head < kCrashRingSize;
  // The note of the watchdog belongs to the run it ended, and to no other.
  const bool wdt_note = reset == ESP_RST_TASK_WDT && s_wdt_magic == kWdtMagic &&
                        keptTextValid(s_wdt_kept, sizeof(s_wdt_kept));
  s_wdt_magic = 0;

  if (ring_valid && reason != nullptr) {
    // The ring unrolled, oldest first, in a copy (PSRAM if there is).
    const size_t used = s_ring_full ? kCrashRingSize : s_ring_head;
    char *text = static_cast<char *>(heap_caps_malloc_prefer(kCrashRingSize, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                                             MALLOC_CAP_DEFAULT));
    s_full = static_cast<char *>(heap_caps_malloc_prefer(kCrashFullMax, 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
                                                         MALLOC_CAP_DEFAULT));
    if (text != nullptr) {
      for (size_t i = 0; i < used; i++) {
        text[i] = s_ring[s_ring_full ? (s_ring_head + i) % kCrashRingSize : i];
      }
      crashTail(text, used, s_ring_full != 0, s_tail, sizeof(s_tail));
      if (s_full != nullptr) {
        crashFullLog(text, used, s_ring_full != 0, s_full, kCrashFullMax);
      }
      free(text);
    }
    snprintf(s_reason, sizeof(s_reason), "%s", reason);
    snprintf(s_wdt, sizeof(s_wdt), "%s", wdt_note ? s_wdt_kept : "");
    s_last_reboots = s_reboots;
    // An earlier report that still waits for the server, with its core dump
    // in flash: the new report replaces it, but the dump must not be
    // blamed on this crash, and is still erased when this report is
    // confirmed.
    const bool old_dump = keptValid(s_kept) && s_kept.has_dump != 0;
    if (reset != ESP_RST_BROWNOUT) {
      readCoreDump();
    }
    if (old_dump) {
      if (!s_has_dump || s_dump_id == s_kept.dump_id) {
        // No new dump was written (a brownout or an RTC watchdog writes
        // none): the one in flash is still the old one, not this crash's.
        s_task[0] = '\0';
        s_bt[0]   = '\0';
        s_dump_id = s_kept.dump_id;
      }
      s_has_dump = true;
    }
    s_pending = true;
    s_kept    = {};
    snprintf(s_kept.reason, sizeof(s_kept.reason), "%s", s_reason);
    snprintf(s_kept.task, sizeof(s_kept.task), "%s", s_task);
    snprintf(s_kept.bt, sizeof(s_kept.bt), "%s", s_bt);
    snprintf(s_kept.tail, sizeof(s_kept.tail), "%s", s_tail);
    snprintf(s_kept.wdt, sizeof(s_kept.wdt), "%s", s_wdt);
    s_kept.reboots  = s_last_reboots;
    s_kept.has_dump = s_has_dump ? 1 : 0;
    s_kept.dump_id  = s_dump_id;
    s_kept.magic    = kKeptMagic;
    ESP_LOGW(TAG, "the last run ended in %s (restart %lu since power-on); task [%s]; watchdog [%s]; last lines: %s",
             s_reason, static_cast<unsigned long>(s_last_reboots), s_task, s_wdt, s_tail);
  } else if (s_kept.magic == kKeptMagic && reset != ESP_RST_POWERON && !keptValid(s_kept)) {
    ESP_LOGW(TAG, "a kept crash report was damaged and is dropped");
    s_kept.magic = 0;
  } else if (s_kept.magic == kKeptMagic && reset != ESP_RST_POWERON) {
    // The report of an earlier crash that the server never confirmed.
    snprintf(s_reason, sizeof(s_reason), "%s", s_kept.reason);
    snprintf(s_task, sizeof(s_task), "%s", s_kept.task);
    snprintf(s_bt, sizeof(s_bt), "%s", s_kept.bt);
    snprintf(s_tail, sizeof(s_tail), "%s", s_kept.tail);
    // Not part of keptValid: a report kept by an image that had no such
    // field has whatever was in RTC memory there, and is still a good report.
    snprintf(s_wdt, sizeof(s_wdt), "%s", keptTextValid(s_kept.wdt, sizeof(s_kept.wdt)) ? s_kept.wdt : "");
    s_last_reboots = s_kept.reboots;
    s_has_dump     = s_kept.has_dump != 0;
    s_dump_id      = s_kept.dump_id;
    s_pending      = true;
    ESP_LOGW(TAG, "a crash report of an earlier run (%s) still waits to be sent", s_reason);
  }
  if (reset == ESP_RST_POWERON && !s_pending) {
    s_kept.magic = 0;
  }

  // RTC memory can keep the magic through a short power cut: the count of
  // restarts since power-on starts again all the same.
  if (!ring_valid || reset == ESP_RST_POWERON) {
    s_ring_magic = kRingMagic;
    s_reboots    = 0;
  }
  s_ring_head = 0;
  s_ring_full = 0;
  s_reboots   = s_reboots + 1;
  s_next      = esp_log_set_vprintf(logHook);
}

bool crashReportPending()
{
  return s_pending && !s_sent;
}

size_t crashReportJson(char *buf, size_t len)
{
  if (!crashReportPending()) {
    return 0;
  }
  const size_t n = crashTelemetryJson(s_reason, s_last_reboots, s_tail, s_task, s_bt, s_wdt, s_full, buf, len);
  // Without the whole log if it does not fit.
  return (n > 0) ? n : crashTelemetryJson(s_reason, s_last_reboots, s_tail, s_task, s_bt, s_wdt, "", buf, len);
}

void crashReportSent()
{
  if (!crashReportPending()) {
    return;
  }
  s_sent       = true;
  s_kept.magic = 0;
  free(s_full);
  s_full = nullptr;
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
  if (s_has_dump) {
    const esp_err_t err = esp_core_dump_image_erase();
    ESP_LOGI(TAG, "crash report confirmed by the server; core dump erased: %s", esp_err_to_name(err));
    return;
  }
#endif
  ESP_LOGI(TAG, "crash report confirmed by the server");
}

CrashReportStatus crashReportStatus()
{
  CrashReportStatus st = {};
  st.pending           = s_pending;
  st.sent              = s_sent;
  st.reboots           = s_last_reboots;
  snprintf(st.reason, sizeof(st.reason), "%s", s_pending ? s_reason : "");
  snprintf(st.task, sizeof(st.task), "%s", s_task);
  st.tail = s_tail;
  st.wdt  = s_wdt;
  return st;
}
