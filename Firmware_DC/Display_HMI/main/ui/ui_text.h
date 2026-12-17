/*
 * Small helpers shared by the screens of the display: the clock of the board
 * and what the actuation field of CTRL,STATE says is on.
 */
#pragma once

#include <cstddef>
#include <cstdio>
#include <ctime>

#include "disp_board_state.h"
#include "protocol/CommTask.h"

// Field actuation of CTRL,STATE: actuation::k* of hmi_link.h
// (components/incunest_dc_hmi_link), the writer of the line.
inline constexpr int kUiActTemperature     = 1;
inline constexpr int kUiActHumidity        = 2;
inline constexpr int kUiActTempAndHumidity = 3;
// Field controlMode of CTRL,STATE.
inline constexpr int kUiModeAir = 1;

inline bool uiTempOn(const DispState &st)
{
  return st.actuation == kUiActTemperature || st.actuation == kUiActTempAndHumidity;
}

inline bool uiHumOn(const DispState &st)
{
  return st.actuation == kUiActHumidity || st.actuation == kUiActTempAndHumidity;
}

// Local civil time of the board: its epoch plus its time-zone offset, moved
// on by the age of the CTRL,TIME it came in. false without a time (the caller
// shows "--:--"). A time whose zone the board does not know is UTC, and the
// date says so (stage D6): the current display shows it as if it were local.
inline bool uiClockText(const BoardClock &c, char *time_text, size_t time_len, char *date_text,
                        size_t date_len)
{
  if (!c.time_known || c.board_time.epoch == 0) {
    return false;
  }
  const time_t t = static_cast<time_t>(c.board_time.epoch) +
                   static_cast<time_t>(c.board_time.tz_quarters) * 900 +
                   static_cast<time_t>(c.board_time_age_ms / 1000u);
  struct tm tm_utc = {};
  gmtime_r(&t, &tm_utc);
  snprintf(time_text, time_len, "%02d:%02d", tm_utc.tm_hour, tm_utc.tm_min);
  snprintf(date_text, date_len, "%02d/%02d/%04d%s", tm_utc.tm_mday, tm_utc.tm_mon + 1,
           tm_utc.tm_year + 1900, c.board_time.tz_source == 0 /* TZ_SOURCE_NONE */ ? " UTC" : "");
  return true;
}
