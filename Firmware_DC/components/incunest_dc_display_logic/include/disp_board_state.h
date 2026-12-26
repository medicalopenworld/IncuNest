/*
 * What the display reads of the lines of the motherBoard (stage D1).
 *
 * Pure logic, tested on a PC. Formats of Firmware/PROTOCOL.md v2.6.0, as
 * the DC motherBoard writes them: CTRL,STATE (hmiFormatState() of
 * components/incunest_dc_hmi_link), CTRL,TEL, CTRL,DUTY and CTRL,TIME
 * (motherBoard/main/tasks/CommTask.cpp) and CTRL,ALM (hmiFormatAlarm()).
 * The writer of the board is the contract: the host tests read what it
 * writes.
 *
 * Every parser is all or nothing: a malformed line leaves *out untouched and
 * returns false. A field out of its range, a number that is not finite, or
 * text after the last field rejects the line (stricter than the current
 * display, which takes what sscanf takes).
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "alarm_ids.h"
#include "modules/control/alarm_history.h" // ALARM_HISTORY_CAPACITY

// CTRL,TEL,<air>,<skin>,<hum>,<comm>. A temperature below -900 or a humidity
// of -1 is "no valid measurement" (protocol.h); the display shows "--".
struct DispTel {
  bool air_valid;
  float air_c;
  bool skin_valid;
  float skin_c;
  bool hum_valid;
  int hum_pct;
};
bool dispParseTel(const char *line, DispTel *out);

// CTRL,DUTY,<heater>,<humidifier>: 0..255 each, what the board really applies.
struct DispDuty {
  int heater;
  int humidifier;
};
bool dispParseDuty(const char *line, DispDuty *out);
// CTRL,NET,<modem>: the 2G link (NET_MODEM_* of protocol.h, 0..8).
bool dispParseNet(const char *line, uint8_t *modem);

// CTRL,TIME,<epoch>,<tzQuarters>,<tzSource>,<timeSource>. epoch 0: the board
// has no time. Otherwise it must lie in [PROTO_EPOCH_MIN, PROTO_EPOCH_MAX).
struct DispTime {
  uint32_t epoch;
  int tz_quarters; // PROTO_TZ_QUARTERS_MIN..MAX
  int tz_source;   // TzSource
  int time_source; // Proto_TimeSource
};
bool dispParseTime(const char *line, DispTime *out);

// CTRL,STATE: the fields of HmiStateFields (hmi_link.h), same order. A line
// has 12 to 24 fields (older boards send fewer); fields missing at the end
// take the safe value the current display gives them
// (Firmware/Display_HMI/src/tasks/CommTask.cpp, its CTRL,STATE handling),
// written next to each field in disp_board_state.cpp.
struct DispState {
  int actuation;            // actuation::k* of hmi_link.h, 0..3
  int controlMode;          // 0 skin, 1 air
  double airSetpoint;       // degrees C
  double skinSetpoint;      // degrees C
  double humiditySetpoint;  // %
  int phototherapy;         // 0/1
  int audioSilenced;
  long serialNumber;
  int hwNumber;
  char hwRevision;
  char fwVersion[24];
  int alarmCount;
  int skinModeEnabled;
  int commStatus;           // COMM_STATUS_*
  double photoTimeRemaining; // minutes
  int language;             // Language of control_types.h
  int skinProbeState;       // SKIN_PROBE_*
  uint32_t alarmBitmask;    // bit n: alarm id n present
  uint32_t silencedBitmask; // bit n: its audio paused
  int alarmTest;            // ALARM_TEST_IDLE when no test runs
  int silenceLeftS;
  int linkBars;
  uint32_t latchedBitmask;  // bit n: latched, waits for a manual reset
  uint32_t activeSeq;       // the baby in charge, 0 if nobody
  int fields;               // how many fields the line had
};
bool dispParseState(const char *line, DispState *out);

// CTRL,ALM,<id>,<title>,<description>,<active>,<priority>. The title comes
// with its priority mark already in front (hmiFormatAlarm()); the description
// may itself hold commas, so the last two fields are read from the end.
struct DispAlarm {
  int id;                                   // 1..ALARM_COUNT-1
  char title[ALARM_TITLE_MAX_CHARS + 1];
  char desc[ALARM_DESC_MAX_CHARS + 1];
  bool active;
  int priority;                             // AlarmPriority
};
bool dispParseAlarm(const char *line, DispAlarm *out);

// CTRL,ALM_DESC,<id>,<title>,<description>: the answer to HMI,ALM_DESC_REQ
// (stage D2). The description may hold commas: it is the rest of the line.
struct DispAlarmDesc {
  int id;                                   // 0..ALARM_COUNT-1 (0: generic text)
  char title[ALARM_TITLE_MAX_CHARS + 1];
  char desc[ALARM_DESC_MAX_CHARS + 1];
};
bool dispParseAlarmDesc(const char *line, DispAlarmDesc *out);

// CTRL,ALM_HISTORY,<n>{,<id>,<prio>,<resolved>,<raised>,<cleared>,<limit>,
// <value>,<title>}: the answer to HMI,ALM_HISTORY_REQ (stage D2), at most
// ALARM_HISTORY_CAPACITY entries, the most recent first. Epochs are UTC, 0 when
// the board had no time; limit and value are x100, 0 and 0 when the condition
// has none.
struct DispHistoryEntry {
  int id;
  int priority;          // AlarmPriority when it was raised
  bool resolved;
  uint32_t raised_epoch;
  uint32_t cleared_epoch;
  int limit_centi;
  int value_centi;
  char title[ALARM_TITLE_MAX_CHARS + 1];
};
struct DispAlarmHistory {
  int count;
  DispHistoryEntry entries[ALARM_HISTORY_CAPACITY];
};
bool dispParseAlarmHistory(const char *line, DispAlarmHistory *out);

// The message name of a line ("CTRL,STATE"), without its fields: what is safe
// to log of a line (profile lines carry a baby's name). Returns its length.
size_t dispLineTag(const char *line, char *out, size_t len);
