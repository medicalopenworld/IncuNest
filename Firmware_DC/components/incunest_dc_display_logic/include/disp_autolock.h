/*
 * IncuNest-DC display, stage D3: when the screen locks and how it unlocks.
 *
 * As the current display (Firmware/Display_HMI/src/tasks/UITask.cpp:
 * inactivity_timer_cb, LockScreenAnyTouch_cb, UnlockCont_event_cb,
 * unlock_timeout_cb):
 *   - 20 s without a touch on the main screen: it locks (kAutoLockMs);
 *   - a touch on the lock screen opens the prompt; the prompt closes again
 *     after 5 s without a hold (kPromptMs) or with a touch outside it;
 *   - holding the prompt 2 s unlocks (kHoldMs); letting go earlier starts
 *     the hold again from zero;
 *   - the padlock of the main screen locks at once.
 * Three differences, on purpose:
 *   - the hold lasts the 2 s its text says (the current display says 2 s and
 *     unlocks at 1.5 s; Alex, 2026-12-15);
 *   - the prompt is part of the locked state: the waveform and the vitals
 *     go on behind it (the current display stopped drawing them);
 *   - nothing here decides which screens keep the lock away: the caller
 *     passes `hold_off` (the alarm list is open, for one).
 * No alarm, link loss or probe event locks or unlocks, as today.
 *
 * Pure logic: times in ms of a monotonic clock, no LVGL.
 */
#pragma once

#include <cstdint>

class DispAutolock {
public:
  static constexpr uint32_t kAutoLockMs = 20000;
  static constexpr uint32_t kPromptMs   = 5000;
  static constexpr uint32_t kHoldMs     = 2000;

  enum class Mode : uint8_t { Unlocked, Locked, Prompt };

  // Starts unlocked (the current display starts on the main screen).
  Mode mode() const { return mode_; }
  bool locked() const { return mode_ != Mode::Unlocked; }

  // Called on every refresh. inactive_ms: time since the last touch on the
  // panel. hold_off: something on screen that must not be covered by the lock
  // (its time does not count: the 20 s start again when it closes).
  void poll(uint32_t now, uint32_t inactive_ms, bool hold_off);

  // The padlock of the main screen.
  void lockNow();

  // A touch on the lock screen outside the prompt: opens it, or closes it
  // if it was open.
  void touchLockScreen(uint32_t now);

  // The finger goes down on / comes up from the prompt.
  void holdStart(uint32_t now);
  void holdEnd(uint32_t now);

  // Share of the hold done, 0..1000 (for the progress bars).
  uint32_t holdPermille(uint32_t now) const;

private:
  Mode mode_            = Mode::Unlocked;
  bool holding_         = false;
  uint32_t hold_since_  = 0;
  uint32_t prompt_since_ = 0;
  // Last moment that counts as activity besides a touch: the unlock, and
  // every poll with hold_off on. The time idle is the shorter of this and
  // the inactivity of the panel.
  uint32_t activity_ms_ = 0;
};
