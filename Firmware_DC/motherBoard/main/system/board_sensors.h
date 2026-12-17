/*
 * Sensors soldered on the motherBoard V19: supply rails (two INA3221), the
 * raw reading of the skin probe (ADS1110) and the identity of the charger.
 *
 * Stage E1.1 only reads them. Conversions to clinical values (skin
 * temperature and its calibration) arrive with the clinical function.
 */
#pragma once

#include <cstdint>

enum class Rail { System, Phototherapy, Fan, Heater, Usb };

// Configures the two INA3221 and powers the skin probe divider. false if
// either INA3221 is missing.
bool boardSensorsInit(void);

// Bus voltage and current of one rail. false if its INA3221 did not answer.
bool boardReadRail(Rail rail, float *volts, float *amps);

// One conversion of the skin probe input, in millivolts.
bool skinProbeReadMillivolts(float *millivolts, bool *saturated);
