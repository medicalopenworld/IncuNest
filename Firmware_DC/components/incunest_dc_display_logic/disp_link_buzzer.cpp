#include "disp_link_buzzer.h"

#include "alarm_audio_pattern.h"
#include "alarm_ids.h"
#include "alarm_policy.h" // ALARM_AUDIO_PAUSE_MS

// The pause of the display's own signal lasts what the pause of any alarm of
// the board lasts, so the operator meets one rule (IEC 60601-1-8 6.8.3).
static_assert(DispLinkBuzzer::kPauseMs == ALARM_AUDIO_PAUSE_MS,
              "the link-lost pause must last as the pause of the board's alarms");

namespace {

int32_t since(uint32_t now_ms, uint32_t then_ms)
{
  return static_cast<int32_t>(now_ms - then_ms);
}

// ALARM_HMI_LINK_LOST is a MEDIUM priority condition on the board
// (alarm_ids.h), and the display sounds the same pattern for the same
// condition: two signals with different rhythms for one condition is what
// IEC 60601-1-8 6.3.3.1 forbids (alarm_audio_pattern.h).
constexpr int kPriority = ALARM_PRIORITY_MEDIUM;

} // namespace

void DispLinkBuzzer::update(bool lost, uint32_t now_ms)
{
  if (!lost) {
    // The link is back: silence, and a pause does not carry over to the next
    // loss, which is a new alarm condition and must be heard (a pause applies
    // to the condition that was present when the operator paused it).
    lost_   = false;
    paused_ = false;
    return;
  }
  if (!lost_) {
    // A new loss: the pattern starts from the beginning of a burst, so the
    // first pulses are heard at once.
    lost_       = true;
    lost_since_ = now_ms;
    paused_     = false;
    return;
  }
  if (paused_ && since(now_ms, paused_at_) >= static_cast<int32_t>(kPauseMs)) {
    // The pause ended by itself (audio paused, not off: 6.8). The burst
    // starts again from its beginning, at once.
    paused_     = false;
    lost_since_ = now_ms;
  }
}

bool DispLinkBuzzer::on(uint32_t now_ms) const
{
  // A pause whose time is over keeps the buzzer quiet until update() restarts
  // the burst from its beginning, so a burst is never heard cut in its middle.
  if (!lost_ || paused_) {
    return false;
  }
  const uint32_t period  = alarm_audio_burst_period_ms(kPriority);
  const uint32_t elapsed = static_cast<uint32_t>(since(now_ms, lost_since_)) % period;
  return alarm_audio_pulse_on(elapsed, kPriority);
}

void DispLinkBuzzer::pause(uint32_t now_ms)
{
  if (!lost_) {
    return; // nothing sounds: there is nothing to pause
  }
  paused_    = true;
  paused_at_ = now_ms;
}

bool DispLinkBuzzer::paused(uint32_t now_ms) const
{
  return lost_ && paused_ && since(now_ms, paused_at_) < static_cast<int32_t>(kPauseMs);
}

uint32_t DispLinkBuzzer::pause_left_ms(uint32_t now_ms) const
{
  if (!paused(now_ms)) {
    return 0;
  }
  return kPauseMs - static_cast<uint32_t>(since(now_ms, paused_at_));
}
