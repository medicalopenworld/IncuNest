#include "disp_link_watch.h"

#include "protocol.h"

static_assert(DispLinkWatch::kTimeoutMs == PROTO_BOARD_LINK_TIMEOUT_MS,
              "the display must take the link as lost after the protocol's silence");

namespace {

int32_t since(uint32_t now_ms, uint32_t then_ms)
{
  return static_cast<int32_t>(now_ms - then_ms);
}

// Ages are kept below this, so that a signed difference never wraps even
// after weeks of silence (2^31 ms is 24.8 days): far above every threshold
// of this class, so it changes no decision.
constexpr int32_t kAgeCap = 0x40000000; // about 12.4 days

} // namespace

void DispLinkWatch::start(uint32_t now_ms)
{
  started_      = true;
  started_ms_   = now_ms;
  last_line_ms_ = now_ms;
  last_poll_ms_ = now_ms;
  seen_         = false;
}

void DispLinkWatch::line(uint32_t now_ms)
{
  seen_         = true;
  last_line_ms_ = now_ms;
}

void DispLinkWatch::poll(uint32_t now_ms)
{
  if (!started_) {
    return;
  }
  const int32_t gap = since(now_ms, last_poll_ms_);
  if (gap > static_cast<int32_t>(kDeafGapMs)) {
    // The link task did not run for `gap`: the board may have been talking
    // all along into a buffer nobody read. That time is not held against
    // it, or a busy display would raise a false positive link-lost alarm.
    // The line time moves forward, never past now.
    //
    // Only what exceeds kDeafGapMs is excused, not the whole gap: a caller
    // whose loop is slower than kDeafGapMs by design would otherwise excuse
    // every second of silence and never see the link lost. With this it sees
    // it late, never not at all.
    const uint32_t excused = static_cast<uint32_t>(gap) - kDeafGapMs;
    if (since(now_ms, last_line_ms_) > static_cast<int32_t>(excused)) {
      last_line_ms_ += excused;
    } else {
      last_line_ms_ = now_ms;
    }
  }
  last_poll_ms_ = now_ms;
  if (since(now_ms, last_line_ms_) > kAgeCap) {
    last_line_ms_ = now_ms - static_cast<uint32_t>(kAgeCap);
  }
  if (since(now_ms, started_ms_) > kAgeCap) {
    started_ms_ = now_ms - static_cast<uint32_t>(kAgeCap);
  }
}

bool DispLinkWatch::alive(uint32_t now_ms) const
{
  // A board never heard is not alive: the display has no figure of it.
  if (!started_ || !seen_) {
    return false;
  }
  const int32_t s = since(now_ms, last_line_ms_);
  return s < static_cast<int32_t>(kTimeoutMs);
}

bool DispLinkWatch::lost(uint32_t now_ms) const
{
  if (!started_ || alive(now_ms)) {
    return false;
  }
  // Boot grace: on the V19 a restart of the board also cuts the 5 V of the
  // display, so both start together and the board may need longer than the
  // timeout to send its first line. Once the board was seen, the plain
  // timeout applies.
  return seen_ || since(now_ms, started_ms_) >= static_cast<int32_t>(kBootGraceMs);
}

uint32_t DispLinkWatch::silence_ms(uint32_t now_ms) const
{
  if (!started_) {
    return 0;
  }
  const int32_t s = since(now_ms, last_line_ms_);
  return s > 0 ? static_cast<uint32_t>(s) : 0u;
}
