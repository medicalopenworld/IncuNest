/*
 * The timer of the phototherapy (step B4 of E1.2), as pure logic. Port of the
 * timer of src/tasks/CommTask.cpp of the current firmware: the three branches
 * of the receiver of the display, getRemainingPhotoTime(), photoTimerPersist()
 * and photoTimerForget(). The latch against a late line of the display is the
 * module of the current firmware, unchanged (photo_expiry_latch.h).
 *
 * The board owns the timer. The display orders `photo` (0/1) and the minutes
 * left in every line, once a second, and shows the time the board sends back.
 *
 *   photo=1, minutes>0   a session with a timer. It arms the timer only if no
 *                        timer runs, or if the minutes differ by more than 1
 *                        from what is left: the display sends back, cut to the
 *                        minute, the time the board has just sent, and
 *                        without the margin every line would re-arm the timer
 *                        (known_issues.md, entry 15: a session lost 14 minutes
 *                        in 26 s).
 *   photo=0              off. It stops the timer and clears the stored time.
 *   photo=1, minutes=0   ambiguous: a session without a timer, or the last
 *                        minute of one with it. A running timer is left alone.
 *
 * When the time is over the lamp goes off and a `photo=1` without minutes is
 * ignored until the display sends `photo=0`: it is a line from before the
 * display learned that the session ended.
 *
 * The time left is stored when the timer is armed and once a minute, rounded
 * up, so that a reset that resumes the phototherapy resumes its timer too.
 *
 * This class writes nothing: it says what to store and the caller does it.
 *
 * Differences with the current firmware, on purpose:
 *   - Everything runs in the task of the caller. There the timer is read and
 *     written from two tasks without protection.
 *
 * Known limit, kept: a line of the display delayed 2 minutes or more re-arms
 * the timer with its old value.
 */
#pragma once

#include <cstdint>

#include "modules/control/photo_expiry_latch.h"

// The time left is stored once a minute (CommTask.cpp).
inline constexpr uint32_t kPhotoTimerSavePeriodMs = 60000;

struct PhotoTimerEvents {
  bool photo_on;     // command(): the order to apply, after the latch
  bool filtered_log; // command(): a late line was ignored; say so in the log
  bool started;      // command(): the timer was armed with `minutes`
  bool stopped;      // command(): a running timer was stopped by the display
  bool expired;      // tick(): the time is over: lamp off, store "phototherapy off"
  bool store;        // store `minutes` as the time left
  bool forget;       // clear the stored time left, if there is one
  int minutes;
};

class PhototherapyTimer {
 public:
  PhototherapyTimer();

  // After a reset that resumes the phototherapy: the stored minutes, 0 if none.
  void restore(int minutes, uint32_t now_ms);

  // Call often, and before command() in the same pass.
  PhotoTimerEvents tick(uint32_t now_ms);

  // One valid line of the display (photo_hmi_fields_valid()).
  PhotoTimerEvents command(bool photo_on, int minutes, uint32_t now_ms);

  bool active(void) const { return active_; }
  // Seconds left, 0 without a timer.
  long remainingSeconds(uint32_t now_ms) const;
  // What CTRL,STATE carries: MM.SS (18.33 is 18 min 33 s), 0 without a timer.
  double remainingField(uint32_t now_ms) const;

 private:
  int remainingMinutesUp(uint32_t now_ms) const;

  PhotoExpiryLatch latch_ = {};
  bool active_            = false;
  int minutes_            = 0; // what the timer was armed with
  uint32_t start_ms_      = 0;
  uint32_t last_save_ms_  = 0;
  bool prev_photo_        = false;
};