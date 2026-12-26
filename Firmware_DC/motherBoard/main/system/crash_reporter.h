#pragma once
/*
 * Crash report (E1.3 step 6), as CrashReporter of the current firmware: the
 * log is copied to a ring in RTC memory, which survives a panic or a
 * watchdog restart (not a power cut). On the start-up after a crash the
 * ring and the core dump summary become one telemetry message with the
 * Crash_* keys, sent once on the first connection with ThingsBoard.
 */
#include <stddef.h>
#include <stdint.h>

// First thing in app_main: reads what the last run left and starts the copy
// of the log. Before incunest_dc_bench_log_start, which chains to it.
void crashReporterInit();

// A crash report waits to be sent.
bool crashReportPending();

// The message, built in buf; 0 if nothing waits.
size_t crashReportJson(char *buf, size_t len);

// The server confirmed the message (PUBACK of a QoS 1 publish): the report
// is dropped, and so is the core dump it came from (so a later crash without
// one is not blamed on this one). Until then the report waits, also across a
// restart that is not a crash.
void crashReportSent();

struct CrashReportStatus {
  bool pending;
  bool sent;
  char reason[12];
  uint32_t reboots;
  char task[20];
  const char *tail; // the last lines, clean for JSON (valid for the whole run)
  const char *wdt;  // what the task watchdog blamed, or empty (the same)
};
CrashReportStatus crashReportStatus();
