/*
 * Alarm lines of the link with the Display_HMI (step A5 of E1.2): what the
 * display asks, and what the motherBoard tells it. Pure logic, tested on a PC.
 * Formats of Firmware/PROTOCOL.md, as the current firmware writes and reads
 * them (src/system/security.cpp, sendAlarmUSB(); src/tasks/CommTask.cpp).
 *
 * The motherBoard owns the alarm information: identity, priority and text in
 * the language of the unit travel resolved, and the display only shows them.
 *
 * Reading is stricter than in the current firmware on one point: a line with
 * text after its last field, or with a field out of range, is dropped whole.
 */
#pragma once

#include <cstddef>

#include "alarm_ids.h"
#include "control_types.h"
#include "modules/control/alarm_history.h"

// HMI,ALM_SILENCE,<id>,<0|1>: pause (1) or resume (0) the audio of one condition.
bool hmiParseAlmSilence(const char *line, AlarmId *id, bool *on);

// HMI,ALM_RESET,<id>: manual reset of one latched alarm, id 1..ALARM_COUNT-1.
// The current firmware also takes the line without an id, or with id 0, as
// "every latched alarm"; here that line is refused (finding PRB-135): the
// display never sends it, and a line cut short must not reset them all.
bool hmiParseAlmReset(const char *line, AlarmId *id);

// HMI,ALM_DESC_REQ,<id>: title and description of one alarm. Id 0 is taken, as
// today: it gets the generic text.
bool hmiParseAlmDescReq(const char *line, AlarmId *id);

// Exactly "HMI,ALM_TEST" and "HMI,ALM_HISTORY_REQ".
bool hmiIsAlmTest(const char *line);
bool hmiIsAlmHistoryReq(const char *line);

// Each of these writes one line with its '\n' and returns its length, or 0 if
// it does not fit: a line cut short is never sent, the display would read part
// of it.

// CTRL,ALM,<id>,<mark title>,<description>,<active>,<priority>. len: at least
// ALARM_LINE_BUF_SIZE.
size_t hmiFormatAlarm(char *buf, size_t len, AlarmId id, bool active, Language lang);

// CTRL,ALM_DESC,<id>,<title>,<description>.
size_t hmiFormatAlarmDesc(char *buf, size_t len, AlarmId id, Language lang);

// CTRL,ALM_HISTORY,<n>{,<id>,<prio>,<resolved>,<raised>,<cleared>,<limit>,
// <value>,<title>}. entries[0] is the most recent. len: at least
// ALARM_HISTORY_LINE_BUF_SIZE.
size_t hmiFormatAlarmHistory(char *buf, size_t len, const AlarmHistoryEntry *entries, size_t count,
                             Language lang);

// The audioSilenced field of CTRL,STATE: there are alarms and none of them can
// be silenced any more (what the display needs to offer its silence button).
int hmiAudioSilencedField(unsigned alarm_bitmask, bool any_silenceable);

// The silenceLeftS field of CTRL,STATE: seconds, rounded up.
int hmiSilenceLeftField(unsigned silence_left_ms);
