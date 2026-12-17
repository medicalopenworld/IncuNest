#include "disp_autolock.h"

void DispAutolock::poll(uint32_t now, uint32_t inactive_ms, bool hold_off)
{
  switch (mode_) {
  case Mode::Unlocked: {
    if (hold_off) {
      activity_ms_ = now; // the 20 s count from when it ends
      return;
    }
    const uint32_t since_activity = now - activity_ms_;
    const uint32_t idle = inactive_ms < since_activity ? inactive_ms : since_activity;
    if (idle >= kAutoLockMs) {
      mode_    = Mode::Locked;
      holding_ = false;
    }
    break;
  }
  case Mode::Prompt:
    if (holding_) {
      if (now - hold_since_ >= kHoldMs) {
        mode_        = Mode::Unlocked;
        holding_     = false;
        activity_ms_ = now;
      }
    } else if (now - prompt_since_ >= kPromptMs) {
      mode_ = Mode::Locked;
    }
    break;
  case Mode::Locked:
    break;
  }
}

void DispAutolock::lockNow()
{
  mode_    = Mode::Locked;
  holding_ = false;
}

void DispAutolock::touchLockScreen(uint32_t now)
{
  if (mode_ == Mode::Locked) {
    mode_         = Mode::Prompt;
    prompt_since_ = now;
    holding_      = false;
  } else if (mode_ == Mode::Prompt && !holding_) {
    mode_ = Mode::Locked;
  }
}

void DispAutolock::holdStart(uint32_t now)
{
  if (mode_ != Mode::Prompt) {
    return;
  }
  holding_    = true;
  hold_since_ = now;
}

void DispAutolock::holdEnd(uint32_t now)
{
  if (mode_ != Mode::Prompt || !holding_) {
    return;
  }
  holding_      = false;
  prompt_since_ = now; // the 5 s start again from the release
}

uint32_t DispAutolock::holdPermille(uint32_t now) const
{
  if (mode_ != Mode::Prompt || !holding_) {
    return 0;
  }
  const uint32_t done = now - hold_since_;
  return done >= kHoldMs ? 1000 : done * 1000 / kHoldMs;
}
