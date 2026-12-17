#include "disp_alarm_view.h"

#include "alarm_policy.h"

#include <cstring>

// How the board fills the three bitmasks of CTRL,STATE (send_state_to_hmi()
// of motherBoard/main/tasks/CommTask.cpp, from AlarmEngine::publish() of
// components/incunest_dc_alarms and alarm_machine of incunest_dc_logic):
//
//   alarmBitmask    every condition not INACTIVE: PENDING (inside its
//                   announcement delay), ACTIVE, SILENCED or ACKED; a latched
//                   one stays here too, since it is still signalled.
//   silencedBitmask the conditions in SILENCED (AUDIO PAUSED by the operator).
//   latchedBitmask  alarm_machine_is_latched(): latching (today only
//                   ALARM_HEATER_FAULT, alarm_policy.cpp), its cause gone,
//                   and not INACTIVE: it waits for a manual reset.
//   audioSilenced   1 when there are alarms and none is ACTIVE: nothing left
//                   that the operator can silence (hmiAudioSilencedField()).
//
// And how the board answers the buttons:
//   HMI,ALM_SILENCE,<id>,1  alarm_machine_silence(): only an ACTIVE condition
//                           goes to SILENCED; anything else is ignored.
//   HMI,ALM_SILENCE,<id>,0  alarm_machine_unsilence(): only a SILENCED one.
//   HMI,ALM_RESET,<id>      alarm_machine_reset(): only a latched one.
//
// From that, the button of one row (the board still decides; this only
// avoids offering a button that the board would ignore):
//   1. latched              -> Reset. The cause is gone and the reset ends the
//                              signal and its audio (IEC 60601-2-19
//                              201.15.4.2.1: a latched alarm needs a manual act).
//   2. silenced             -> Resume. The operator can end the pause at any
//                              time (IEC 60601-1-8 6.8.4).
//   3. present, and audioSilenced is 0
//                           -> Silence, for this condition alone (6.8.1: the
//                              pause of one condition does not touch the
//                              others).
//   4. otherwise            -> None. With audioSilenced at 1 no condition is
//                              ACTIVE, so a present one that is not silenced
//                              is PENDING or ACKED, and the board would
//                              ignore a silence.
// A board older than the fields (fewer than 19 or 23 of CTRL,STATE) sends no
// silencedBitmask or latchedBitmask; the parser gives 0, the safe side of the
// current display: at worst it offers a silence for what was already silent,
// never hides that an alarm is silent, and never offers a reset.

namespace {

// alarmBitmask of a board that does not send it (disp_board_state.cpp).
constexpr uint32_t kBitmaskUnknown = 0xFFFFFFFFu;

constexpr uint32_t validMask()
{
  uint32_t m = 0;
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    m |= 1u << i;
  }
  return m;
}

bool bit(uint32_t mask, int id)
{
  return (mask & (1u << id)) != 0;
}

} // namespace

void dispAlarmTableClear(DispAlarmTable *t)
{
  if (t == nullptr) {
    return;
  }
  memset(t, 0, sizeof(*t));
}

void dispAlarmTableStore(DispAlarmTable *t, const DispAlarm &a)
{
  if (t == nullptr || a.id <= ALARM_NONE || a.id >= ALARM_COUNT) {
    return;
  }
  t->by_id[a.id] = a;
  t->known[a.id] = true;
}

void DispAlarmList::update(const DispState &state, const DispAlarmTable &table, uint32_t now_ms)
{
  // Presence: alarmBitmask. A board that does not send it (fewer than 18
  // fields) leaves it "unknown", and then presence is what the CTRL,ALM lines
  // said, as the current display does (it syncs with the bitmask only when
  // it is not (uint32_t)-1).
  uint32_t present = 0;
  if (state.alarmBitmask == kBitmaskUnknown) {
    for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
      if (table.known[i] && table.by_id[i].active) {
        present |= 1u << i;
      }
    }
  } else {
    present = state.alarmBitmask;
  }
  // Bits of ids this display does not know (a newer board) are not shown:
  // there is no text nor priority for them. The board keeps sounding them.
  const uint32_t listed = (present | state.latchedBitmask) & validMask();

  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    if (bit(listed, i)) {
      if (!listed_[i]) {
        listed_[i]   = true;
        since_ms_[i] = now_ms;
      }
    } else {
      listed_[i] = false;
    }
  }

  count_ = 0;
  for (int i = ALARM_NONE + 1; i < ALARM_COUNT; ++i) {
    if (!bit(listed, i)) {
      continue;
    }
    DispAlarmRow r = {};
    r.id           = i;
    r.text_known   = table.known[i];
    // Before its CTRL,ALM arrives, the priority of the shared table the board
    // itself uses (alarm_priority()), never LOW by default: understating the
    // urgency of a condition is the unsafe side (IEC 60601-1-8 6.3.2).
    r.priority     = table.known[i] ? table.by_id[i].priority
                                    : static_cast<int>(alarm_priority(static_cast<AlarmId>(i)));
    r.silenced     = bit(state.silencedBitmask, i);
    r.latched      = bit(state.latchedBitmask, i);
    if (r.latched) {
      r.button = DispAlarmButton::Reset;
    } else if (r.silenced) {
      r.button = DispAlarmButton::Resume;
    } else if (bit(present, i) && state.audioSilenced == 0) {
      r.button = DispAlarmButton::Silence;
    } else {
      r.button = DispAlarmButton::None;
    }

    // Insertion in order: higher priority first (IEC 60601-1-8 6.3.2.2.2:
    // with several conditions the most urgent must be identifiable), then
    // the one listed first, then the lower id.
    const uint32_t age_r = now_ms - since_ms_[i];
    int pos              = count_;
    while (pos > 0) {
      const DispAlarmRow &q = rows_[pos - 1];
      const uint32_t age_q  = now_ms - since_ms_[q.id];
      const bool before     = r.priority > q.priority || (r.priority == q.priority && age_r > age_q);
      if (!before) {
        break;
      }
      rows_[pos] = q;
      --pos;
    }
    rows_[pos] = r;
    ++count_;
  }
}

bool dispAlarmFlashOn(int priority, uint32_t now_ms)
{
  // IEC 60601-1-8 6.3.2.2.1, Table 2: HIGH 1.4..2.8 Hz, MEDIUM 0.4..0.8 Hz,
  // both with a duty cycle of 20..60 %; LOW constant. 250/250 ms is 2 Hz and
  // 750/750 ms 0.67 Hz, both 50 %. The phase follows the uptime counter; at
  // its wrap (every 49.7 days) one period is shorter, which is harmless.
  if (priority < 0) {
    return false; // no alarm
  }
  if (priority == ALARM_PRIORITY_LOW) {
    return true;
  }
  if (priority == ALARM_PRIORITY_MEDIUM) {
    return (now_ms % 1500u) < 750u;
  }
  // HIGH, and any unknown priority: overstating the urgency is the safe side
  // (the same choice as alarm_priority() for an unknown id).
  return (now_ms % 500u) < 250u;
}
