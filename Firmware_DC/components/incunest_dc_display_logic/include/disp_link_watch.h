/*
 * Whether the link with the motherBoard is alive, seen from the display
 * (stage D1).
 *
 * Pure logic, tested on a PC. The board sends several lines a second; after
 * PROTO_BOARD_LINK_TIMEOUT_MS of silence the link is lost and the display
 * stops showing figures as current and raises its own link-lost signal
 * (the board raises ALARM_HMI_LINK_LOST on its side). Two refinements:
 *   - boot grace: after the display starts, the board may still be booting
 *     (on the V19 a restart of the board also cuts the 5 V of the display);
 *     the signal waits kBootGraceMs unless the board was already seen;
 *   - deaf time: if the link task itself did not run for a while (poll()
 *     called after a gap longer than kDeafGapMs), that gap is not counted
 *     against the board, which may have been talking all along.
 * Times are uint32_t milliseconds; every difference is taken with a signed
 * cast, so the wrap of the counter does no harm.
 */
#pragma once

#include <cstdint>

class DispLinkWatch {
 public:
  static constexpr uint32_t kTimeoutMs   = 5000;  // PROTO_BOARD_LINK_TIMEOUT_MS
  static constexpr uint32_t kBootGraceMs = 15000;
  static constexpr uint32_t kDeafGapMs   = 1000;

  void start(uint32_t now_ms);
  void line(uint32_t now_ms); // a valid line of the board arrived
  void poll(uint32_t now_ms); // every loop of the link task

  bool seen() const { return seen_; }
  bool alive(uint32_t now_ms) const;
  // The display's own link-lost condition: not alive, and either the board
  // was seen once or the boot grace is over.
  bool lost(uint32_t now_ms) const;
  uint32_t silence_ms(uint32_t now_ms) const;

 private:
  uint32_t started_ms_   = 0;
  uint32_t last_line_ms_ = 0;
  uint32_t last_poll_ms_ = 0;
  bool started_          = false;
  bool seen_             = false;
};
