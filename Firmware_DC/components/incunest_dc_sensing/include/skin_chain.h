/*
 * Processing of the skin probe, from millivolts to the temperature the
 * device uses, in the order of applyNTCResult() of the current firmware
 * (Firmware/motherBoard/src/modules/sensors/sensors_module.cpp):
 *
 *   1. fault, by resistance: below 800 ohm short circuit, above 6000 ohm or
 *      outside the divider open circuit; a fault gives no temperature;
 *   2. conversion to degC (YSI 400 table, 10..42 degC; outside it, none);
 *   3. 6th-order Butterworth low-pass, 0.5 Hz at 5 readings a second
 *      (fn = 0.2); on the first valid reading since start-up the filter
 *      starts on that reading instead of rising from 0;
 *   4. two-point calibration, if one is stored (raw range not 0):
 *        T = (T - rawLow) * refRange / rawRange + refLow;
 *   5. plus the fine tuning;
 *   6. below 0 degC, 0.
 */
#pragma once

#include "butterworth.h"

enum class SkinProbeReading {
  Ok,
  Short, // short circuit, or a partial one (moisture across the connector)
  Open,  // open circuit: probe unplugged, or the ADC saturated
};

SkinProbeReading skinProbeFault(float millivolts);

struct SkinCalibration {
  float rawLow;
  float rawRange; // 0: no calibration stored
  float referenceRange;
  float referenceLow;
  float fineTune; // degC, added after the calibration
};

struct SkinResult {
  bool valid;               // a temperature this reading
  SkinProbeReading reading; // fault class of this reading
  float celsius;            // the temperature of the device (0 if not valid)
  float filtered;           // after the filter, before calibration and fine tune
};

// Readings at 5 per second (SKIN_SENSOR_UPDATE_PERIOD_MS = 200 ms).
constexpr double kSkinFilterFn = 2.0 * 0.5 / (1000.0 / 200.0);

class SkinChain {
public:
  SkinChain() : filter_(kSkinFilterFn) {}

  // `saturated`: the ADC read its full scale. The current firmware drops
  // such a reading without classifying it; here it counts as an open
  // circuit, which is what it is on the V19 (above ~10 kohm).
  SkinResult update(float millivolts, bool saturated, const SkinCalibration &cal);

private:
  ButterworthLowPass<6> filter_;
  bool primed_ = false;
};
