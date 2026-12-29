#include "phototherapy_control.h"

#include <cmath>

PhototherapyControl::PhototherapyControl()
{
  photo_slew_init(&slew_);
  photo_fault_init(&fault_);
}

// recapVariables(): a valid seed is the working PWM of the first session.
void PhototherapyControl::setStoredSeed(uint8_t stored_seed)
{
  if (stored_seed == 0 || was_lit_) {
    return;
  }
  intensity_  = stored_seed;
  saved_seed_ = stored_seed;
}

void PhototherapyControl::setStoredOvercurrent(bool kept)
{
  stored_over_ = kept;
  if (!kept || was_lit_) {
    return;
  }
  overcurrent_ = true;
  if (intensity_ > kPhotoInitialPwm) {
    intensity_ = kPhotoInitialPwm;
  }
}

// photoSampleIsNew(): the loop only moves on a reading it has not used yet.
// With a frozen reading below the target it would climb to the full PWM
// without the current being able to answer.
bool PhototherapyControl::takeNewSample(const PhototherapyInputs &in)
{
  if (!in.monitor_answering || (loop_seq_valid_ && in.sample_seq == loop_seq_seen_)) {
    return false;
  }
  loop_seq_valid_ = true;
  loop_seq_seen_  = in.sample_seq;
  return true;
}

PhototherapyOutputs PhototherapyControl::update(const PhototherapyInputs &in, uint32_t now_ms)
{
  // --- too much current (finding PRB-71) ----------------------------------------
  // Judged on the lamp as it was lit in the cycle before, with each new
  // reading once. Ordering the phototherapy off is what allows a new try.
  if (!in.ordered_on) {
    overcurrent_ = false;
    over_count_  = 0;
    over_amps_   = 0.0f;
  } else if (!was_lit_) {
    over_count_ = 0;
  } else if (!overcurrent_ && in.monitor_answering &&
             (!over_seq_valid_ || in.sample_seq != over_seq_seen_)) {
    if (std::isfinite(in.current_a) && in.current_a > kPhotoOvercurrentA) {
      if (++over_count_ >= kPhotoOvercurrentReadings) {
        overcurrent_ = true;
        over_amps_   = in.current_a;
        // The next try starts no higher than a first session does. Not from
        // the lowest PWM: a good lamp takes less than 0.05 A there, and the
        // loop does not move below that.
        if (intensity_ > kPhotoInitialPwm) {
          intensity_ = kPhotoInitialPwm;
        }
      }
    } else {
      over_count_ = 0;
    }
  }
  over_seq_valid_ = true;
  over_seq_seen_  = in.sample_seq;

  const bool lit = in.ordered_on && !in.must_cut && in.may_run && !overcurrent_;

  if (lit && !was_lit_) {
    // The settling starts at the switch-on only, never on every line of the
    // display: that was defect 17b of the current firmware, with which the
    // loop never ran.
    lit_since_ms_ = now_ms;
    photo_slew_init(&slew_);
  }
  if (!lit) {
    photo_fault_init(&fault_);
    fault_checked_once_ = false;
  }
  was_lit_ = lit;

  const bool settling = lit && static_cast<uint32_t>(now_ms - lit_since_ms_) <= kPhotoSettleMs;
  const bool reading  = std::isfinite(in.current_a);

  // --- the intensity loop (currentMonitor()) ---------------------------------
  bool save_seed = false;
  const bool step_due =
      !stepped_once_ || static_cast<uint32_t>(now_ms - last_step_ms_) > kPhotoControlPeriodMs;
  if (lit && !settling && step_due && reading && in.current_a >= PHOTO_FAULT_MIN_A &&
      takeNewSample(in)) {
    const float error = in.current_a - kPhotoTargetA;
    const int next =
        photo_slew_step(&slew_, static_cast<int>(intensity_), in.current_a, kPhotoTargetA,
                        kPhotoToleranceA, kPhotoMaxStepUp, kPhotoMaxStepDown, kPhotoMinPwm,
                        kPhotoMaxPwm);
    intensity_    = static_cast<uint8_t>(next);
    stepped_once_ = true;
    last_step_ms_ = now_ms;

    // Only a PWM that gives the target is worth keeping: the first version of
    // the current firmware stored any value and left 1.06 A as the seed.
    const bool in_band  = error <= kPhotoToleranceA && error >= -kPhotoToleranceA;
    const bool save_due = !seed_saved_once_ ||
                          static_cast<uint32_t>(now_ms - last_seed_save_ms_) > kPhotoSeedSavePeriodMs;
    if (in_band && intensity_ != saved_seed_ && save_due) {
      save_seed          = true;
      saved_seed_        = intensity_;
      seed_saved_once_   = true;
      last_seed_save_ms_ = now_ms;
    }
  }

  // --- the lamp fault, once a second ------------------------------------------
  if (lit && (!fault_checked_once_ ||
              static_cast<uint32_t>(now_ms - last_fault_ms_) > kPhotoControlPeriodMs)) {
    fault_checked_once_ = true;
    last_fault_ms_      = now_ms;
    const bool advanced = !fault_seq_valid_ || in.sample_seq != fault_seq_seen_;
    fault_seq_valid_    = true;
    fault_seq_seen_     = in.sample_seq;

    PhotoFaultInput what = PHOTO_FAULT_INPUT_SAMPLE;
    if (settling) {
      what = PHOTO_FAULT_INPUT_INACTIVE;
    } else if (!in.monitor_answering || !advanced || !reading) {
      what = PHOTO_FAULT_INPUT_NO_SAMPLE;
    }
    photo_fault_update(&fault_, what, in.current_a);
  }

  PhototherapyOutputs out = {};
  // The cut outlives a restart: told to the store whenever it changes.
  out.save_overcurrent    = overcurrent_ != stored_over_;
  stored_over_            = overcurrent_;
  out.duty                = lit ? intensity_ : 0;
  out.lit                 = lit;
  out.settling            = settling;
  out.cut                 = in.ordered_on && in.must_cut;
  // Off for too much current is a lamp fault for as long as it lasts.
  out.fault               = photo_fault_present(&fault_) || overcurrent_;
  out.overcurrent         = overcurrent_;
  out.save_seed           = save_seed;
  out.intensity           = intensity_;
  return out;
}