#pragma once
/*
 * Crash report, pure part (E1.3 step 6), from CrashReporter.cpp of the
 * current firmware: the last lines of the log before a crash, kept in RTC
 * memory across the restart, turned into text that fits a JSON value, and
 * the telemetry message (the same Crash_* keys).
 *
 * The text is the log as it was written, oldest first, already in one piece
 * (the caller unrolls the ring). With cut_first, its first line is dropped:
 * the ring went round and that line has no beginning.
 */
#include <stddef.h>
#include <stdint.h>

inline constexpr size_t kCrashRingSize = 4096;
inline constexpr size_t kCrashTailMax  = 320;  // CRASH_SUMMARY_TAIL_MAX of the current firmware
inline constexpr size_t kCrashFullMax  = 1400; // with the rest, fits one 2 kB message
inline constexpr size_t kCrashWdtMax   = 128;

// The last lines that say something, oldest first, joined by " | ", with
// nothing that breaks a JSON string (quotes, backslashes, control characters,
// colour codes). If every line was periodic noise, says so.
size_t crashTail(const char *text, size_t n, bool cut_first, char *out, size_t len);

// The whole text in one line, the same cleaning, and if it is longer than
// len - 1 its newest part (the crash is at the end).
size_t crashFullLog(const char *text, size_t n, bool cut_first, char *out, size_t len);

// Crash_reason, Crash_reboots, Crash_log, Crash_task, Crash_bt and, if they
// are not empty, Crash_wdt and Crash_log_full. The strings must already be
// clean (above).
size_t crashTelemetryJson(const char *reason, uint32_t reboots, const char *tail, const char *task,
                          const char *bt, const char *wdt, const char *full, char *out, size_t len);

// What the task watchdog blames (finding PRB-137): the tasks that did not feed
// it in time and the task each core was running, as
// "IDLE0 (CPU 0), comm (CPU 0/1); running: httpd, ipc1". The core dump names
// only the task the panic interrupted, and ESP-IDF prints the blamed ones
// past the log hook, so the log kept in RTC memory never has them.
//
// ESP-IDF gives the blamed tasks as pieces of text
// (esp_task_wdt_print_triggered_tasks): a caption, then for each task
// "\n - ", its name and " (CPU n)". The note is filled in the interrupt of
// the watchdog: no heap, no log, and text that is clean for JSON.
struct CrashWdtNote {
  char text[kCrashWdtMax];
  size_t len;
  bool in_list;
  bool running_begun;
};
void crashWdtNoteBegin(CrashWdtNote &note);
void crashWdtNotePiece(CrashWdtNote &note, const char *piece);
void crashWdtNoteRunning(CrashWdtNote &note, const char *task_name);
