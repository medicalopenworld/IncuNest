#include "heater_selftest.h"

#include <cmath>

void HeaterSelfTest::enter(HeaterTestPhase phase, uint32_t now_ms)
{
  phase_    = phase;
  phase_ms_ = now_ms;
  samples_  = 0;
  sum_      = 0.0f;
  over_max_ = 0;
}

void HeaterSelfTest::finish(uint32_t now_ms)
{
  if (phase_ == HeaterTestPhase::Current) {
    report_.on_ms = now_ms - phase_ms_;
  }
  report_.done = true;
  phase_       = HeaterTestPhase::Done;
}

void HeaterSelfTest::start(uint32_t now_ms)
{
  report_   = HeaterTestReport();
  have_seq_ = false;
  enter(HeaterTestPhase::Offset, now_ms);
}

uint32_t HeaterSelfTest::update(const HeaterTestInputs &in, uint32_t now_ms)
{
  if (!running()) {
    return 0;
  }
  if (in.stop) {
    report_.stopped = true;
    finish(now_ms);
    return 0;
  }
  // The sample that was already there when the test started says nothing
  // about this phase: only the ones that arrive afterwards count.
  bool fresh = false;
  if (!have_seq_) {
    have_seq_ = true;
    last_seq_ = in.amps_seq;
  } else if (in.amps_seq != last_seq_) {
    last_seq_ = in.amps_seq;
    fresh     = true;
  }
  const uint32_t in_phase = now_ms - phase_ms_;

  if (phase_ == HeaterTestPhase::Offset) {
    if (fresh) {
      sum_ += in.amps;
      if (++samples_ >= kHeaterTestOffsetSamples) {
        report_.offset_a = sum_ / static_cast<float>(samples_);
        enter(HeaterTestPhase::Current, now_ms);
      }
    } else if (in_phase >= kHeaterTestOffsetMaxMs) {
      report_.no_monitor = true;
      finish(now_ms);
    }
    return running() && phase_ == HeaterTestPhase::Current ? kHeaterTestDuty : 0;
  }

  // HeaterTestPhase::Current
  bool over = false, settled = false;
  if (fresh && in_phase >= kHeaterTestSettleMs) {
    const float amps = in.amps - report_.offset_a;
    report_.amps     = amps;
    if (!std::isfinite(amps)) {
      // Not a number: every comparison below would be false and the test
      // would pass after 8 s at full power. No usable reading: a fault.
      report_.no_monitor = true;
      finish(now_ms);
      return 0;
    }
    window_[samples_ % kHeaterTestWindow] = amps;
    ++samples_;
    // Two readings in a row above the maximum: no need to wait further.
    over_max_ = (amps > kHeaterTestMaxA) ? over_max_ + 1 : 0;
    over      = over_max_ >= 2;
    if (samples_ >= kHeaterTestWindow) {
      float lo = window_[0], hi = window_[0];
      for (int i = 1; i < kHeaterTestWindow; ++i) {
        lo = (window_[i] < lo) ? window_[i] : lo;
        hi = (window_[i] > hi) ? window_[i] : hi;
      }
      settled = (hi - lo) < (kHeaterTestMaxA - kHeaterTestMinA) * kHeaterTestStableRatio &&
                amps >= kHeaterTestMinA && amps <= kHeaterTestMaxA;
    }
  }
  if (!over && !settled && in_phase < kHeaterTestCurrentMaxMs) {
    return kHeaterTestDuty;
  }
  if (samples_ == 0) {
    report_.no_monitor = true;
  } else if (report_.amps < kHeaterTestMinA) {
    report_.current_low = true;
  } else if (report_.amps > kHeaterTestMaxA) {
    report_.current_high = true;
  }
  finish(now_ms);
  return 0;
}
