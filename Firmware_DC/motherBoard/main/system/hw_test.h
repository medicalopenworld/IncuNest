/*
 * The hardware test of the motherBoard (E1.5), started from the display
 * (Settings -> HARDWARE TEST, lines HMI,FTEST,*). A task of its own runs the
 * steps one after another and leaves the lines for the display
 * (CTRL,FTEST*) in a queue that the communication task empties.
 *
 * What decides each step is pure logic (incunest_dc_control/hw_test_judge.h, with
 * the differences with the current firmware). What switches something on
 * goes through the short orders of the actuators module, which obey the alarm
 * cut and their current limits and end by themselves: if this task stopped,
 * nothing would stay on for more than a few seconds.
 *
 * The test ends, with the steps left as SKIP, on an ABORT of the display,
 * when the display stops sending lines for 5 s, when the display orders a
 * control or the phototherapy on, or after 6 minutes.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "factory_test.h"

// Once, before the communication task runs. `fw` is the version shown in
// the step SYSINFO.
void hwTestInit(const char *fw);

// HMI,FTEST,START (id FTEST_ID_NONE) or HMI,FTEST,RUN,<id>. `control_on`:
// the display has a control or the phototherapy on. true if it started;
// false with the reason to send in CTRL,FTEST_REJECT.
bool hwTestStart(unsigned id, bool control_on, FtestReject *reject);

void hwTestAbort(void);
void hwTestConfirm(unsigned id, bool ok);

// A line for the display (with its "\n"), if there is one.
bool hwTestTakeLine(char *buf, size_t len);

bool hwTestRunning(void);

// JSON object for /debug/state: running, last results. 0 if it does not fit.
size_t hwTestJson(char *buf, size_t len);

// The result of the last whole run for ThingsBoard telemetry, if it has not
// been sent: its length (0 if none), and in *seq what to give back to
// hwTestReportSent() once the server has it.
size_t hwTestReportJson(char *buf, size_t len, uint32_t *seq);
void hwTestReportSent(uint32_t seq);
