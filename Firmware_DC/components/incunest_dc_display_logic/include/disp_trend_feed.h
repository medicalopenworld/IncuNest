/*
 * What the display feeds its 24 h trend with (stage D7): the sample of a
 * moment out of the last CTRL,TEL and CTRL,STATE, the alarm marks out of the
 * alarm mask of CTRL,STATE, and when the trend must be emptied.
 *
 * The current display takes the alarm marks from a queue the link task fills
 * and never empties the trend: the next baby sees the curves of the one
 * before. Here the marks come from the state the screens already read, and
 * the trend is emptied when another baby takes charge (decisions of Alex,
 * 2026-12-15).
 *
 * Pure logic: no LVGL, no RTOS, tested on the PC (test_dc_disp_trend_feed).
 */
#pragma once

#include <stdint.h>

#include "disp_board_state.h"
#include "disp_trend_types.h"

// The sample of now. A measurement goes in only when the telemetry is current
// (tel_live) and that measurement is valid; a set point only when the state
// is current (state_live) and that magnitude is under control
// (trend_setpoint_validity). Everything else is TREND_NO_DATA: the trace is
// cut there instead of showing an old figure as if it were a reading.
TrendSample dispTrendSample(bool tel_live, const DispTel &tel, bool state_live,
                            const DispState &state);

struct DispTrendEdge {
  uint8_t id;  // alarm id, 1..31
  bool raised; // true: the condition appears; false: it is gone
};

class DispTrendFeed {
 public:
  // The alarms whose bit changed since the last current state, by id. An
  // alarm already present in the first state seen is a raised mark (the mask
  // starts at zero). With a state that is not current nothing changes and the
  // last mask is kept: what happened meanwhile is marked when the link is
  // back. Returns how many were written (never more than max).
  int alarmEdges(bool state_live, uint32_t alarm_mask, DispTrendEdge *out, int max);

  // true when a baby takes charge (activeSeq, 0: nobody) who is not the last
  // one that had it: the trend is to be emptied, none of it is theirs.
  //   - On the board a baby is in charge only while a therapy is on, so
  //     "nobody" comes with every pause: it empties nothing, and the same
  //     baby back in charge (out with the mother for a while) finds their
  //     trend. After a discharge the trend of that baby stays until the next
  //     one takes charge.
  //   - The first baby after the display started with nobody in charge
  //     empties it too: what was recorded is the warm-up of an empty
  //     incubator.
  //   - A baby already in charge in the first state the display sees is not
  //     a change (the display restarted in the middle of a therapy), and a
  //     state that is not current says nothing.
  bool babyChanged(bool state_live, uint32_t active_seq);

 private:
  uint32_t mask_   = 0;
  bool state_seen_    = false; // a current state was seen since the start
  uint32_t last_baby_ = 0;     // the last baby in charge, 0: none yet
};
