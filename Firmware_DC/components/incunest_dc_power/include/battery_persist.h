/*
 * When the percentage of the battery gauge is worth storing (block B5 of
 * E1.2), as batt_gauge_persist() of the current firmware decides it. With the
 * mains the gauge integrates the charge from the last known percentage, so
 * that percentage must survive a power-off; it is written only every
 * kBatteryPersistStepPct points and on reaching 100, about 20 writes for a
 * whole discharge or charge.
 *
 * Stored as an unsigned byte in the NVS namespace "batt", key "soc", the
 * place of the current firmware.
 */
#pragma once

#include "modules/control/battery_gauge.h"

inline constexpr int kBatteryPersistStepPct = 5;
inline constexpr char kBatteryNamespace[]   = "batt";
inline constexpr char kBatteryKeySoc[]      = "soc";

// saved_pct: what is stored, or a negative number if nothing is.
bool batteryPersistDue(int saved_pct, const BatteryGauge &gauge);
