/*
 * Periodic reading of the sensors that feed the display: skin probe and air
 * sensor. One task owns those sensors; everybody else reads its last result.
 *
 * Stage E1.1: raw values. No calibration, no filter and no fault
 * classification of the skin probe, and nothing is done with the values
 * beyond showing them. All that arrives with the clinical function.
 */
#pragma once

#include <cstdint>

struct SensorsSnapshot {
  // Skin probe. *_c holds the last valid value; *_ok_ms is the time
  // (esp_log_timestamp) it was taken, 0 if there has been none.
  float skin_c;
  uint32_t skin_ok_ms;
  // Last conversion of the skin probe input, valid or not.
  bool skin_read_ok; // the ADC answered
  bool skin_saturated;
  float skin_mv;

  // Air sensor on J14.
  float air_c;
  uint32_t air_ok_ms;
  float humidity_pct;
  uint32_t humidity_ok_ms;
  float air_redundant_c;
  uint32_t air_redundant_ok_ms;
};

// Looks for the air sensor and starts the task. Call once, after the 5 V rail
// is up and boardSensorsInit() has run.
void sensorsStart(void);

SensorsSnapshot sensorsSnapshot(void);

// true if a value taken at ok_ms is recent enough to be shown.
bool sensorReadingFresh(uint32_t ok_ms);
