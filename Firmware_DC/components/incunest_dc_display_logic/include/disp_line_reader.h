/*
 * Lines of the motherBoard as the display receives them (stage D1).
 *
 * Pure logic, tested on a PC. The UART is also the console of both ESP32s,
 * so the stream carries log text too; this only cuts it into lines. A line
 * longer than kLineMax is dropped whole, end of line included: half a line
 * is never handed on, since its fields would be read as a shorter message.
 */
#pragma once

#include <cstddef>
#include <cstdint>

class DispLineReader {
 public:
  // Longest line taken, without its end of line: CTRL,ALM_HISTORY and the
  // profile lines reach about 1 kB (alarm_ids.h, baby_profile_protocol.h).
  static constexpr size_t kLineMax = 1536;

  // Feeds one byte. true when a whole line has just ended ('\n'): line() then
  // holds it without "\r\n", NUL-terminated, valid until the next push() or
  // reset(). An empty line is not reported.
  bool push(char c);

  const char *line() const { return buf_; }
  size_t length() const { return len_; }

  // Drops a half line, for example after the task did not read for a while.
  void reset();

  uint32_t lines() const { return lines_; }       // lines handed on
  uint32_t too_long() const { return too_long_; } // lines dropped for length

 private:
  char buf_[kLineMax + 1] = {};
  size_t len_             = 0;
  bool overflow_          = false;
  bool ready_             = false; // the last push() ended a line
  uint32_t lines_         = 0;
  uint32_t too_long_      = 0;
};
