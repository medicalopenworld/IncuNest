/*
 * The start-up test of the heater that a cold start owes (finding PRB-125).
 *
 * On a cold start the fan is tested first, and the heater only with a fan
 * that has just shown it works. Until 2026-12-26 the test of the heater was
 * asked for once: if the fan did not pass its own test, or an alarm cut the
 * heater while it was being tested, the heater was never judged, and nothing
 * remembered it. The fan failure of the test goes away by itself as soon as
 * the fan is seen turning well, so the temperature control could start with
 * a heater that nobody had tested: an open or miswired heater was first told
 * by the low temperature alarm, after the 30 min of the stabilisation window.
 *
 * Here the test stays owed until it gives a verdict (passed, or a fault of
 * the heater declared):
 *   - while it is owed the control orders no heat;
 *   - it is asked for again once nothing cuts the heater and the fan has been
 *     seen turning well for kHeaterColdTestFanProofMs in a row (the heater is
 *     never powered over a fan that is not moving air: IEC 60601-2-19,
 *     201.12.3.101).
 * A restart that resumes a therapy owes nothing: the current firmware does
 * not test there either, and heater_lock.h keeps what was found before it.
 *
 * Pure logic, no hardware.
 */
#pragma once

#include <cstdint>

inline constexpr uint32_t kHeaterColdTestFanProofMs = 3000;

class HeaterColdTest {
 public:
  void begin(bool cold_start)
  {
    owed_    = cold_start;
    proving_ = false;
  }

  // Still owed: the control may not order heat.
  bool owed() const { return owed_; }

  // The test of the cold start judged the heater (it passed, or its fault was
  // declared), or its output cannot be used at all, which is declared as a
  // fault too. A test that was stopped judged nothing: do not call this.
  void onVerdict()
  {
    owed_    = false;
    proving_ = false;
  }

  // Once a cycle. `clear`: no start-up test is running or waiting and nothing
  // cuts the heater. `fan_turning`: the fan is energised and its speed is that
  // of a fan that works. True: ask for the test of the heater now.
  bool retry(bool clear, bool fan_turning, uint32_t now_ms)
  {
    if (!owed_ || !clear || !fan_turning) {
      proving_ = false;
      return false;
    }
    if (!proving_) {
      proving_  = true;
      since_ms_ = now_ms;
      return false;
    }
    if (static_cast<uint32_t>(now_ms - since_ms_) < kHeaterColdTestFanProofMs) {
      return false;
    }
    proving_ = false; // the next one, if this test judges nothing, proves the fan again
    return true;
  }

 private:
  bool owed_         = false;
  bool proving_      = false;
  uint32_t since_ms_ = 0;
};
