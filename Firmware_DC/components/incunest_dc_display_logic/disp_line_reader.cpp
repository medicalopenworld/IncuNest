#include "disp_line_reader.h"

// The buffer has kLineMax + 1 bytes. A line of exactly kLineMax characters
// ending in "\r\n" needs all of them before its '\n' arrives (the '\r' goes in
// the last byte), so the '\r' is the only byte taken past kLineMax; it is
// removed at the '\n', which leaves room for the terminator.
bool DispLineReader::push(char c)
{
  if (ready_) {
    // The line handed on by the previous push() is gone from here on.
    ready_  = false;
    len_    = 0;
    buf_[0] = '\0';
  }

  if (c == '\n') {
    if (overflow_) {
      // End of a line that was too long (already counted) or of the half line
      // dropped by reset(): nothing of it is handed on.
      overflow_ = false;
      len_      = 0;
      return false;
    }
    if (len_ > 0 && buf_[len_ - 1] == '\r') {
      --len_;
    }
    if (len_ == 0) {
      return false; // an empty line is not reported
    }
    buf_[len_] = '\0';
    ready_     = true;
    ++lines_;
    return true;
  }

  if (overflow_) {
    return false; // rest of a line being dropped
  }
  const bool fits = len_ < kLineMax || (len_ == kLineMax && c == '\r');
  if (!fits) {
    // Dropped whole: half a line would be read as a shorter message. Counted
    // now, so that the counter is right even if the '\n' never comes.
    overflow_ = true;
    len_      = 0;
    ++too_long_;
    return false;
  }
  buf_[len_++] = c;
  return false; // a line ends only with '\n'
}

void DispLineReader::reset()
{
  // The bytes that come next may be the middle of a line (the task did not
  // read and the UART dropped bytes): skip up to the next '\n', not counted
  // as too long.
  len_      = 0;
  ready_    = false;
  overflow_ = true;
  buf_[0]   = '\0';
}
