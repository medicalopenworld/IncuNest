#include "phototherapy_timer.h"

PhototherapyTimer::PhototherapyTimer() { photo_expiry_latch_init(&latch_); }

void PhototherapyTimer::restore(int minutes, uint32_t now_ms)
{
  if (minutes <= 0) {
    return;
  }
  active_       = true;
  minutes_      = minutes;
  start_ms_     = now_ms;
  last_save_ms_ = now_ms;
}

long PhototherapyTimer::remainingSeconds(uint32_t now_ms) const
{
  if (!active_) {
    return 0;
  }
  const long elapsed = static_cast<long>(static_cast<uint32_t>(now_ms - start_ms_) / 1000u);
  const long left    = static_cast<long>(minutes_) * 60 - elapsed;
  return left > 0 ? left : 0;
}

// Minutes left, rounded up: what is stored and what a new order is compared with.
int PhototherapyTimer::remainingMinutesUp(uint32_t now_ms) const
{
  return static_cast<int>((remainingSeconds(now_ms) + 59) / 60);
}

double PhototherapyTimer::remainingField(uint32_t now_ms) const
{
  const long left = remainingSeconds(now_ms);
  return static_cast<double>(left / 60) + static_cast<double>(left % 60) / 100.0;
}

// getRemainingPhotoTime() and the store of every minute.
PhotoTimerEvents PhototherapyTimer::tick(uint32_t now_ms)
{
  PhotoTimerEvents ev = {};
  if (!active_) {
    return ev;
  }
  if (remainingSeconds(now_ms) <= 0) {
    active_  = false;
    minutes_ = 0;
    photo_expiry_latch_expire(&latch_);
    // One task only here: the pending store of the latch is this event.
    (void)photo_expiry_latch_take_persist_off(&latch_);
    ev.expired = true;
    ev.forget  = true;
    return ev;
  }
  if (static_cast<uint32_t>(now_ms - last_save_ms_) > kPhotoTimerSavePeriodMs) {
    last_save_ms_ = now_ms;
    ev.store      = true;
    ev.minutes    = remainingMinutesUp(now_ms); // photoTimerPersist(): never below 1
    if (ev.minutes < 1) {
      ev.minutes = 1;
    }
  }
  return ev;
}

PhotoTimerEvents PhototherapyTimer::command(bool photo_on, int minutes, uint32_t now_ms)
{
  PhotoTimerEvents ev = {};
  // The latch goes first: all that follows uses the filtered order.
  const bool photo = photo_expiry_latch_filter(&latch_, photo_on, minutes);
  ev.photo_on      = photo;
  ev.filtered_log  = photo_expiry_latch_take_filter_log(&latch_);

  if (photo && minutes > 0) {
    const int left   = active_ ? remainingMinutesUp(now_ms) : 0;
    const int delta  = minutes - left;
    const bool fresh = !active_;
    const bool real  = delta > 1 || delta < -1;
    if (fresh || real) {
      active_       = true;
      minutes_      = minutes;
      start_ms_     = now_ms;
      last_save_ms_ = now_ms;
      // Stored now, not a minute later: a reset inside the first minute would
      // bring the lamp back on with no timer at all.
      ev.started = true;
      ev.store   = true;
      ev.minutes = minutes;
    }
  } else if (!photo) {
    if (active_) {
      active_    = false;
      minutes_   = 0;
      ev.stopped = true;
    }
    // Also with no timer running: this is how an old stored time is swept. A
    // timer stopped by hand must not come back after a reset.
    ev.forget = true;
  } else {
    // On, with 0 minutes. With a timer running it is its last minute: left
    // alone. With none and coming from off, a session without a timer starts,
    // which must not inherit a stored time.
    if (!active_ && !prev_photo_) {
      ev.forget = true;
    }
  }
  prev_photo_ = photo;
  return ev;
}