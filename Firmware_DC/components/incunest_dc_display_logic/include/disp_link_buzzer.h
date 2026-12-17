/*
 * The display's own audible signal when the link with the motherBoard is
 * lost (stage D1).
 *
 * Pure logic, tested on a PC. With the link lost the board may be dead and
 * silent, so the display sounds by itself with the MEDIUM pattern of the
 * alarm system (alarm_audio_pattern.h of incunest_dc_logic, the same the
 * board uses for ALARM_HMI_LINK_LOST). The operator can pause it for
 * kPauseMs (IEC 60601-1-8 6.8: audio paused, not off); the pause ends by
 * itself, and also when the link comes back. A new loss after the link came
 * back starts the pattern from its beginning.
 */
#pragma once

#include <cstdint>

class DispLinkBuzzer {
 public:
  static constexpr uint32_t kPauseMs = 600000; // 10 min

  // Call on every loop with the condition of DispLinkWatch::lost().
  void update(bool lost, uint32_t now_ms);

  // Level the buzzer must have now.
  bool on(uint32_t now_ms) const;

  // The operator pauses the signal. Ignored while the link is not lost.
  void pause(uint32_t now_ms);
  bool paused(uint32_t now_ms) const;
  uint32_t pause_left_ms(uint32_t now_ms) const;

 private:
  bool lost_            = false;
  uint32_t lost_since_  = 0;
  bool paused_          = false;
  uint32_t paused_at_   = 0;
};
