/*
 * What the display shows of the alarms (stage D1).
 *
 * Pure logic, tested on a PC. The motherBoard owns the alarm system
 * (components/incunest_dc_alarms): which conditions are present, their
 * priority, their texts in the language of the unit, which are silenced and
 * which are latched. The display only presents them (no alarm policy here,
 * P-8 of the plan), on every screen, IEC 60601-1-8 6.3.2.
 *
 * Sources: CTRL,ALM lines (texts and priority, kept in a DispAlarmTable) and
 * the bitmasks of CTRL,STATE (presence, silence, latch).
 */
#pragma once

#include <cstdint>

#include "alarm_ids.h"
#include "disp_board_state.h"

// Texts and priority of each alarm, as the last CTRL,ALM of each id said.
struct DispAlarmTable {
  DispAlarm by_id[ALARM_COUNT];
  bool known[ALARM_COUNT];
};
void dispAlarmTableClear(DispAlarmTable *t);
void dispAlarmTableStore(DispAlarmTable *t, const DispAlarm &a); // ignores an id out of range

// The button the screen offers for one row. The meaning of each bitmask is
// the board's: read motherBoard/main/tasks/CommTask.cpp and the alarm engine
// in components/incunest_dc_alarms before changing these rules.
enum class DispAlarmButton : uint8_t {
  None,
  Silence, // HMI,ALM_SILENCE,<id>,1: present, audible, can be silenced
  Resume,  // HMI,ALM_SILENCE,<id>,0: its audio is paused
  Reset,   // HMI,ALM_RESET,<id>: latched, the condition is gone
};

struct DispAlarmRow {
  int id;
  int priority;      // AlarmPriority; alarm_priority(id) until its CTRL,ALM is seen
  bool silenced;
  bool latched;
  bool text_known;   // a CTRL,ALM was seen: title and desc in the table
  DispAlarmButton button;
};

// The list of alarms to show, built again on every new state.
class DispAlarmList {
 public:
  // An alarm is listed while its bit is set in alarmBitmask or in
  // latchedBitmask. Order: higher priority first, then the one that appeared
  // first. Remembers when each id appeared (now_ms) to keep that order.
  void update(const DispState &state, const DispAlarmTable &table, uint32_t now_ms);

  int count() const { return count_; }
  const DispAlarmRow &row(int i) const { return rows_[i]; }
  // The first row, or nullptr when there is none.
  const DispAlarmRow *head() const { return count_ > 0 ? &rows_[0] : nullptr; }
  // AlarmPriority of the first row, or -1 when there is none.
  int highest_priority() const { return count_ > 0 ? rows_[0].priority : -1; }

 private:
  DispAlarmRow rows_[ALARM_COUNT] = {};
  uint32_t since_ms_[ALARM_COUNT] = {};
  bool listed_[ALARM_COUNT]       = {};
  int count_                      = 0;
};

// Visual alarm signal, IEC 60601-1-8 6.3.2.2.1 Table 2: HIGH flashes at 2 Hz
// (250 ms on, 250 ms off), MEDIUM at 0.67 Hz (750 ms on, 750 ms off), LOW is
// steady. true when the indicator of that priority is lit at now_ms.
bool dispAlarmFlashOn(int priority, uint32_t now_ms);
