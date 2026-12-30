/*
 * The phototherapy lamp of IncuNest-DC (step B4 of E1.2), as pure logic: no
 * hardware and no RTOS. Port of applyPhotoState() (src/main.cpp), of the
 * intensity loop and the lamp fault check of currentMonitor()
 * (src/modules/sensors/sensors_module.cpp) of the current firmware. The step
 * of the loop (photo_slew) and the decision of the fault (photo_fault) are the
 * modules of the current firmware, unchanged (components/incunest_dc_logic).
 *
 * The lamp is a string of LEDs driven with PWM. Its light follows its
 * current, so the loop regulates the current of the lamp to 0.45 A:
 *
 *   1. Switch-on: the lamp starts at the working PWM of the last session, or
 *      at the stored seed, or at 40 % if there is neither. For 3 s nothing is
 *      regulated nor judged.
 *   2. Then, once a second and only with a new reading of the current, the
 *      PWM takes one step towards the target: 1 count up at most, up to 20
 *      counts down (photo_slew.h). Raising the light is the direction of
 *      clinical risk and goes slowly; lowering it is always safe.
 *   3. Once a second the fault is judged (photo_fault.h): a lamp ordered on
 *      that takes less than 0.05 A for 5 s, or that cannot be measured for
 *      5 s, is ALARM_PHOTO_LAMP_FAULT. The alarm stops nothing.
 *   4. When the current is inside the band and the PWM is not the stored one,
 *      and not more often than once a minute, the caller is told to store the
 *      PWM as the seed of the next sessions.
 *
 *   5. Too much current (finding PRB-71): a lit lamp that takes more than 2.0 A
 *      in 3 readings in a row is switched off, and stays off, with
 *      ALARM_PHOTO_LAMP_FAULT present, until the phototherapy is ordered off.
 *      The next switch-on starts no higher than the 40 % of a first session,
 *      whatever PWM the loop had reached. The lamp stands 4 A and ours takes
 *      about 1.2 A at its peak (Pablo, 2026-12-22): the limit sits between
 *      the two.
 *
 * Reproduced as it is today, on purpose:
 *   - The loop has no upper limit other than the full PWM.
 *   - The loop does not move with a current of exactly 0 (an unplugged lamp).
 *
 * Differences with the current firmware, on purpose:
 *   - `must_cut`: the lamp is off while an alarm says so. There no alarm
 *     switches the lamp off. Which alarms cut is the caller's business; with
 *     `must_cut` always false this is the current behaviour.
 *   - `may_run`: the lamp is off while its output cannot reach it for a reason
 *     that is not a fault (the start-up test of the fan). The fault is not
 *     judged meanwhile.
 *   - Coming back from either, the lamp settles again for 3 s, as after a
 *     switch-on.
 *   - Below 0.05 A the loop holds the PWM. There, with a current above 0 and
 *     below 0.05 A (a bad contact), the loop raises the PWM one count a second
 *     up to the full PWM while the lamp fault is being declared, and the lamp
 *     comes back at full power when the contact does.
 *   - A current that is not a number counts as no reading.
 *   - There nothing looks for a lamp that takes too much current while it
 *     runs: only the loop, 20 counts a second downwards. Here step 5 above.
 *   - The first seed is stored as soon as the current is inside the band.
 *     There, never in the first minute after start-up.
 *   - There the lamp is lit at 10 % in every cold start (actuatorsTest()) and
 *     its working PWM is extrapolated from that reading. Not here: with no
 *     stored seed the first session starts at 40 % and the loop takes it to
 *     the target, upwards one count a second.
 */
#pragma once

#include <cstdint>

#include "modules/control/photo_fault.h"
#include "modules/control/photo_slew.h"

// include/config/task_config.h of the current firmware.
inline constexpr float kPhotoTargetA            = 0.45f; // PHOTO_TARGET_CURRENT
inline constexpr float kPhotoToleranceA         = 0.02f; // PHOTO_TOLERANCE_A
inline constexpr uint32_t kPhotoSettleMs        = 3000;  // PHOTO_SETTLE_MS
inline constexpr uint32_t kPhotoControlPeriodMs = 1000;  // PHOTO_CONTROL_PERIOD_MS
inline constexpr int kPhotoMaxStepUp            = 1;     // PHOTO_MAX_STEP_UP
inline constexpr int kPhotoMaxStepDown          = 20;    // PHOTO_MAX_STEP_DOWN
inline constexpr int kPhotoMinPwm               = 10;    // PHOTO_MIN_PWM
inline constexpr int kPhotoMaxPwm               = 255;   // PWM_MAX_VALUE
// PWM_MAX_VALUE * PHOTOTHERAPY_INITIAL_PWM_PCT / 100, with 40 %.
inline constexpr uint8_t kPhotoInitialPwm       = 102;
// Too much current (finding PRB-71): above kPhotoOvercurrentA in
// kPhotoOvercurrentReadings new readings in a row (0.6 s with a reading every
// 200 ms), with the lamp lit. Well above the 1.2 A the lamp takes at its
// peak and at half the 4 A it stands.
inline constexpr float kPhotoOvercurrentA      = 2.0f;
inline constexpr int kPhotoOvercurrentReadings = 3;
// A new seed is stored once a minute at most (sensors_module.cpp).
inline constexpr uint32_t kPhotoSeedSavePeriodMs = 60000;

struct PhototherapyInputs {
  bool ordered_on;        // the unit has the phototherapy on
  bool must_cut;          // an alarm stops the lamp
  bool may_run;           // the output can reach the lamp
  float current_a;        // the last reading of the current of the lamp
  uint32_t sample_seq;    // counts the readings: a change is a new reading
  bool monitor_answering; // the current monitor answered the last time
};

struct PhototherapyOutputs {
  uint32_t duty;     // what to write to the PWM of the lamp, 0..255
  bool lit;          // the lamp is being driven
  bool settling;     // lit, and inside the 3 s after the switch-on
  bool cut;          // ordered on, and an alarm holds the lamp off
  bool fault;        // the condition of ALARM_PHOTO_LAMP_FAULT is present
  bool overcurrent;  // switched off for too much current, until ordered off
  bool save_seed;    // store `intensity` as the seed, now
  bool save_overcurrent; // store `overcurrent` now: it changed
  uint8_t intensity; // the working PWM of the loop
};

class PhototherapyControl {
 public:
  PhototherapyControl();

  // The PWM seed read from the store, 0 if there is none. Before the first
  // update(); later it is ignored while the lamp is lit.
  void setStoredSeed(uint8_t stored_seed);

  // The lamp was off for too much current when the unit restarted (finding
  // PRB-133): a restart that resumes the phototherapy must not light it again.
  // It stays off, with its fault, until the phototherapy is ordered off, and
  // the next try starts no higher than a first session. Call it when the
  // order of this session is known, before the update() that carries it: an
  // update() without an order would take it as ordered off.
  void setStoredOvercurrent(bool kept);

  // Call at a steady rate, well above once a second.
  PhototherapyOutputs update(const PhototherapyInputs &in, uint32_t now_ms);

  // The reading that switched the lamp off for too much current, 0 if none.
  float overcurrentAmps() const { return over_amps_; }

 private:
  bool takeNewSample(const PhototherapyInputs &in);

  PhotoSlew slew_   = {};
  PhotoFault fault_ = {};

  uint8_t intensity_         = kPhotoInitialPwm; // no seed: 40 %
  uint8_t saved_seed_        = 0;                // 0: nothing stored
  bool seed_saved_once_      = false;
  uint32_t last_seed_save_ms_ = 0;

  bool was_lit_            = false;
  uint32_t lit_since_ms_   = 0;
  bool stepped_once_       = false;
  uint32_t last_step_ms_   = 0;
  bool fault_checked_once_ = false;
  uint32_t last_fault_ms_  = 0;
  bool loop_seq_valid_     = false;
  uint32_t loop_seq_seen_  = 0;
  bool fault_seq_valid_    = false;
  uint32_t fault_seq_seen_ = 0;
  bool overcurrent_        = false; // too much current: off until ordered off
  bool stored_over_        = false; // what the store holds of it, as far as known
  int over_count_          = 0;     // readings above the limit, in a row
  float over_amps_         = 0.0f;
  bool over_seq_valid_     = false;
  uint32_t over_seq_seen_  = 0;
};
