/*
 * Whether the BQ25730 charger has stopped answering (PRB-148).
 *
 * The fault of the charger (alarm 24, DIF-201) was declared only when the
 * watch of the mains had gone blind: no valid reading of the mains for 30 s.
 * But the mains is read from two sources, the status register of the charger
 * and its CHRG_OK pin, and the pin goes on giving a reading when the charger
 * no longer answers on the I2C bus. So a silent charger, which is the case
 * the alarm was asked for (the battery may not be charging), raised nothing.
 *
 * This counts the reads of the status register that nobody answered, one
 * after another. With as many as fit in MAINS_DETECTOR_BLIND_MS the charger
 * counts as silent, and one answer clears it. A count and not a time stamp:
 * a charger that stays silent for weeks must not look alive for a moment
 * when a 32-bit clock in milliseconds wraps.
 *
 * Pure logic, no hardware. Not thread safe: one task calls it (the sensors
 * task, once every MAINS_DETECTOR_SAMPLE_PERIOD_MS).
 */
#pragma once

#include <cstdint>

#include "modules/control/mains_detector.h"

// 150 reads, one every 200 ms: the same 30 s as the blind watch of the mains.
inline constexpr uint16_t kChargerSilentReads =
    static_cast<uint16_t>(MAINS_DETECTOR_BLIND_MS / MAINS_DETECTOR_SAMPLE_PERIOD_MS);
static_assert(MAINS_DETECTOR_BLIND_MS / MAINS_DETECTOR_SAMPLE_PERIOD_MS > 0 &&
                  MAINS_DETECTOR_BLIND_MS / MAINS_DETECTOR_SAMPLE_PERIOD_MS <= 60000u,
              "the count of silent reads must fit its type");

class ChargerSilence {
 public:
  // answered: the charger answered this read of its status register.
  // Returns whether the charger counts as silent after it.
  bool update(bool answered)
  {
    if (answered) {
      misses_ = 0;
    } else if (misses_ < kChargerSilentReads) {
      ++misses_;
    }
    return silent();
  }

  bool silent() const { return misses_ >= kChargerSilentReads; }

 private:
  uint16_t misses_ = 0;
};
