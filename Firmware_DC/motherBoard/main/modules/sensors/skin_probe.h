/*
 * Skin temperature probe (YSI 400 series NTC): from the voltage across the
 * NTC to degrees Celsius. Same functions and the same table as
 * Firmware/motherBoard/src/modules/sensors/sensors_module.cpp, V19 values.
 *
 * Only the raw conversion. The two-point calibration, the fine tuning, the
 * filter and the fault classification arrive with the clinical function.
 */
#pragma once

// Resistance of the NTC in ohms, or NAN if the reading is outside the divider.
float adcToResistance(float adcReading_mV);

// Temperature in degrees Celsius, or NAN outside the table (10..42 degC).
float adcToCelsius(float adcReading_mV);
