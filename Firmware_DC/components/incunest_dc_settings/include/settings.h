/*
 * Settings of the motherBoard kept in NVS: the same namespaces, keys, types,
 * defaults and checks as the current firmware (Firmware/motherBoard/src/
 * system/EEPROM.cpp: initEEPROM(), loaddefaultValues(), migrateFromEEPROM(),
 * recapVariables(); and the restore rule of security_check_reboot_cause() in
 * src/system/initHardware.cpp). Step A2 of E1.2.
 *
 * Pure logic: it talks to NVS only through KvStore, so it is tested on a PC.
 * It decides what the unit would restore after a reset, but applies nothing:
 * no actuator moves in block A of E1.2.
 */
#pragma once

#include <cstdint>

#include "kv_store.h"

// Defaults and limits of the current firmware (V19), with their origin.
namespace settings_defaults {
constexpr uint8_t kLanguage            = 1;     // ENGLISH, main.h defaultLanguage
constexpr uint8_t kControlMode         = 1;     // CONTROL_AIR_MODE
constexpr float   kAirSetpoint         = 32.0f; // presetTemp[CONTROL_AIR], main.cpp:182
constexpr uint8_t kHumiditySetpoint    = 60;    // presetHumidity, main.h:369
constexpr float   kAirSetpointMin      = 30.0f; // AIR_TEMPERATURE_SET_MIN, main.h:374
constexpr float   kAirSetpointMax      = 39.0f; // AIR_TEMPERATURE_SET_MAX = ALARM_AIR_SETPOINT_MAX_C
constexpr int32_t kFanPwrSupplyPwm     = 255;   // FAN_PWR_SUPPLY_PWM, board.h:291 (8-bit PWM)
constexpr float   kHeaterMaxAmps       = 9.5f;  // HEATER_MAX_POWER_AMPS, main.h:117 (HW >= 17)
// Skin mode has its own window (finding PRB-03/PRB-57): the current firmware
// defines it and never checks it. 36.5 is what the display orders in skin
// mode (DIF-09); the current firmware presets 36.
constexpr float   kSkinSetpoint        = 36.5f;
constexpr float   kSkinSetpointMin     = 35.0f; // SKIN_TEMPERATURE_SET_MIN, main.h:373
constexpr float   kSkinSetpointMax     = 37.5f; // SKIN_TEMPERATURE_SET_MAX, main.h:375
// The skin cut-out is 38 since 2026-12-26 (finding PRB-12). In the current
// firmware it is SKIN_TEMPERATURE_SET_MAX, the highest set point itself, so
// any overshoot at that set point trips it. IEC 60601-2-19 201.15.4.2.1 bb
// allows up to 40.
constexpr float   kSkinCutout          = 38.0f;
constexpr float   kSkinCutoutLegacy    = 37.5f; // what every unit stored until then
constexpr uint8_t kSkinCutoutRev       = 1;     // KEY_SKIN_T_MAX_REV once looked at
constexpr float   kAirCutout           = 40.0f; // AIR_THERMAL_CUTOUT_DEFAULT_C, main.h:398
constexpr int32_t kFanCtlPwm           = 130;   // FAN_CTL_PWM_DEFAULT, board.h:292
constexpr uint8_t kFanPidEnabled       = 1;     // FAN_PID_ENABLED_DEFAULT, board.h:335
constexpr int32_t kActuatingPeriodS    = 60;    // TX_GPRS_PERIOD_ACTUATING_S
constexpr int32_t kPhototherapyPeriodS = 180;   // TX_GPRS_PERIOD_PHOTOTHERAPY_S
constexpr int32_t kStandbyPeriodS      = 3600;  // TX_GPRS_PERIOD_STANDBY_S
constexpr uint16_t kPhotoTargetMa      = 450;   // PHOTO_TARGET_CURRENT 0.45 A, task_config.h:81

// A cut-out at or under the highest set point cannot be told from a normal
// overshoot: the unit could not reach what it is asked without a HIGH alarm.
static_assert(kSkinCutout > kSkinSetpointMax, "skin cut-out must be above the highest skin set point");
static_assert(kAirCutout > kAirSetpointMax, "air cut-out must be above the highest air set point");
static_assert(kSkinSetpoint >= kSkinSetpointMin && kSkinSetpoint <= kSkinSetpointMax, "");
static_assert(kAirSetpoint >= kAirSetpointMin && kAirSetpoint <= kAirSetpointMax, "");
} // namespace settings_defaults

struct DeviceSettings {
  // mb_cfg
  uint8_t language;
  int32_t serialNumber;
  uint8_t controlMode;
  float desiredControlTemperature;
  uint8_t desiredControlHumidity;
  int32_t fanPwrSupplyPwm;
  float heaterMaxPowerAmps;
  float skinTemperatureSetMax; // skin thermal cutout
  float airTemperatureSetMax;  // air thermal cutout
  int32_t fanCtlPwm;
  uint8_t fanHasSpeedFeedback;
  uint8_t fanPidEnabled;

  // mb_cal
  float rawSkinLow;
  float rawSkinRange;
  float referenceRange;
  float referenceLow;
  float fineTuneSkin;
  float fineTuneAir;
  // referenceRange == 0: no two-point calibration of the skin probe is stored.
  // Not an error, whatever the name inherited from the current firmware says
  // (finding PRB-36): units are not calibrated one by one, and the probe is
  // then read with its nominal curve.
  bool calibrationError;

  // mb_rt: lifetime counters (as stored; their units are the current firmware's)
  float standbyTime;
  float controlActiveTime;
  float heaterActiveTime;
  float fanActiveTime;
  float phototherapyActiveTime;
  float humidifierActiveTime;

  // mb_gprs: telemetry periods, s
  int32_t actuatingPeriod;
  int32_t phototherapyPeriod;
  int32_t standbyPeriod;

  // mb_state and photo: what was running, and what a reset would restore
  uint8_t actuation;           // ActuationMode, as stored
  bool phototherapy;           // after the cold-boot rule below
  uint8_t phototherapyIntensity; // stored PWM seed, 0 if none or discarded
  bool photoFirstRun;          // false when the stored seed is valid
  int32_t restorePhotoMinutes; // timer to resume, 0 if none
  bool temperatureControl;     // restored only after a reset that is a failure
  bool humidityControl;
};

// What the load found or did. Every field is also written to the log by the
// firmware, so that a bench capture answers "what did it read, and why".
struct SettingsLoadReport {
  bool firstBoot;        // mb_cfg had no "lang": the unit was not initialised
  bool storeUnreadable;  // "lang" could not be read (an error, not a missing key): nothing erased
  bool migrated;         // ... and the legacy "eeprom" blob was migrated
  bool serialRestored;   // first boot kept the serial number written by the flasher
  bool restoreState;     // the reset is one after which the therapy is restored
  bool airCutoutBelowSetpointMax; // stored air cutout < max setpoint (38 °C trap)
  bool skinCutoutRaised;          // stored skin cutout was the old default: now 38 (PRB-12)
  bool skinCutoutNotAboveSetpointMax; // skin cutout in use <= max skin setpoint
  bool photoSeedDiscarded;        // stored PWM seed was for another current target
  bool photoDroppedOnColdBoot;    // phototherapy was on, not resumed after a cold boot
  uint32_t corrected;    // bit per field replaced or clamped on read (SettingsField)
};

// Bits of SettingsLoadReport::corrected.
enum SettingsField : uint32_t {
  FIELD_CTRL_TEMP       = 1u << 0,
  FIELD_FAN_PWR_PWM     = 1u << 1,
  FIELD_HEATER_AMPS     = 1u << 2,
  FIELD_SKIN_CUTOUT     = 1u << 3,
  FIELD_AIR_CUTOUT      = 1u << 4,
  FIELD_FAN_CTL_PWM     = 1u << 5,
  FIELD_FINE_TUNE_SKIN  = 1u << 6,
  FIELD_FINE_TUNE_AIR   = 1u << 7,
  FIELD_ACT_PERIOD      = 1u << 8,
  FIELD_PHOTO_PERIOD    = 1u << 9,
  FIELD_STBY_PERIOD     = 1u << 10,
  FIELD_SKIN_CAL        = 1u << 11, // a coefficient not a number: no calibration
  FIELD_CTRL_MODE       = 1u << 12, // neither skin nor air (finding PRB-35)
  FIELD_CTRL_HUM        = 1u << 13, // above 100 % (finding PRB-35)
};

// The window of the temperature set point in each control mode (1 = air,
// 0 = skin, as controlMode): 30 to 39 in air, 35 to 37.5 in skin. A value that
// is not a number is outside both.
bool settingsSetpointInRange(uint8_t control_mode, double celsius);
// The set point a mode takes when it has none of its own: 32 in air, 36.5 in
// skin.
float settingsDefaultSetpoint(uint8_t control_mode);

// True if the therapy that was running is restored after this reset: every
// reset except power-on and brownout (initHardware.cpp:989). The caller maps
// the reset reason of its platform to these two flags.
bool settingsRestoreAfterReset(bool power_on, bool brownout);

// initEEPROM() + recapVariables(): on the first boot of a unit, migrate the
// legacy layout or write the defaults (clearing the namespaces of the current
// firmware's resetFlash(), mb_wifi included); then read everything with the
// current firmware's defaults and checks. restore_state comes from
// settingsRestoreAfterReset().
SettingsLoadReport settingsLoad(KvStore &kv, bool restore_state, DeviceSettings *out);
