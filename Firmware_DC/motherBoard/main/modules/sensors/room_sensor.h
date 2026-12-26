/*
 * Air-sensor board on connector J14, read over I2C: one or two STS35
 * (temperature) and one SHTC3 (temperature and relative humidity).
 * Same names and the same choice of values as the current firmware.
 *
 * The other kind of air sensor, the SensorBoard over USB on the same
 * connector, is not handled yet.
 */
#pragma once

struct RoomSensorReading {
  bool temperature_valid; // STS35 (mean of those fitted) or, without them, the SHTC3
  float temperature_c;
  bool humidity_valid; // SHTC3
  float humidity_pct;
  bool redundant_valid; // SHTC3 temperature, only when the STS35 gives the main one
  float redundant_c;
};

// Looks for the sensors on J14. If none answers, the pads of J14 go back to
// the USB port and false is returned.
bool initRoomSensor(void);

// Measures. false if there is no valid air temperature. Every few readings it
// also looks again for the sensors that did not answer to initRoomSensor().
bool updateRoomSensor(RoomSensorReading *out);
