#include "heater_stuck.h"

#include <cmath>

void HeaterStuckDetector::reset()
{
  *this = HeaterStuckDetector();
}

bool HeaterStuckDetector::update(const HeaterStuckInputs &in, uint32_t now_ms)
{
  if (tripped_) {
    return true;
  }
  if (!in.heater_off) {
    off_  = false;
    over_ = 0;
    return false;
  }
  if (!off_) {
    off_    = true;
    off_ms_ = now_ms;
    over_   = 0;
  }
  if (now_ms - off_ms_ < kHeaterStuckSettleMs) {
    // Whatever was read up to now may still carry current of before.
    seq_ = in.current_seq;
    return false;
  }
  if (in.current_seq == seq_) {
    return false; // nothing new to look at
  }
  seq_ = in.current_seq;
  if (std::isfinite(in.current_a) && in.current_a > kHeaterStuckAmps) {
    if (++over_ >= kHeaterStuckSamples) {
      tripped_   = true;
      trip_amps_ = in.current_a;
    }
  } else {
    over_ = 0;
  }
  return tripped_;
}
