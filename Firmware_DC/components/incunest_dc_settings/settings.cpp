#include "settings.h"

#include <cmath>
#include <cstring>

#include "control_types.h"                     // NUM_LANGUAGES
#include "alarm_policy.h"                      // alarm_clamp_*_cutout
#include "modules/config/runtime_config_rules.h" // runtime_config_sanitize_*
#include "kv_float.h"
#include "settings_keys.h"

using namespace settings_keys;
namespace d = settings_defaults;

namespace {

// ---- Reads with a default, like Preferences::get*(key, default) ----------

uint8_t getU8Or(KvStore &kv, const char *ns, const char *key, uint8_t def)
{
  uint8_t v = 0;
  return kv.getU8(ns, key, &v) == KvStatus::Ok ? v : def;
}

uint16_t getU16Or(KvStore &kv, const char *ns, const char *key, uint16_t def)
{
  uint16_t v = 0;
  return kv.getU16(ns, key, &v) == KvStatus::Ok ? v : def;
}

int32_t getI32Or(KvStore &kv, const char *ns, const char *key, int32_t def)
{
  int32_t v = 0;
  return kv.getI32(ns, key, &v) == KvStatus::Ok ? v : def;
}

float getFloatOr(KvStore &kv, const char *ns, const char *key, float def)
{
  return kvGetFloatOr(kv, ns, key, def);
}

void setFloat(KvStore &kv, const char *ns, const char *key, float v)
{
  kvSetFloat(kv, ns, key, v);
}

// ---- First boot ------------------------------------------------------------

// resetFlash(): the namespaces the current firmware clears on a first boot.
void resetFlash(KvStore &kv)
{
  const char *const namespaces[] = {NS_CFG, NS_CAL, NS_WIFI, NS_GPRS, NS_RT, NS_STATE, NS_PHOTO};
  for (const char *ns : namespaces) {
    kv.eraseNamespace(ns);
  }
}

// loaddefaultValues(), same keys, types and values.
void writeDefaults(KvStore &kv)
{
  kv.setU8(NS_CFG, KEY_LANG, d::kLanguage);
  kv.setU8(NS_CFG, KEY_CTRL_MODE, d::kControlMode);
  setFloat(kv, NS_CFG, KEY_CTRL_TEMP, d::kAirSetpoint);
  kv.setU8(NS_CFG, KEY_CTRL_HUM, d::kHumiditySetpoint);
  kv.setI32(NS_CFG, KEY_FAN_CTL_PWM, d::kFanCtlPwm);
  kv.setU8(NS_CFG, KEY_FAN_PID_EN, d::kFanPidEnabled);
  kv.setI32(NS_CFG, KEY_FAN_PWR_SUPPLY_PWM, d::kFanPwrSupplyPwm);
  setFloat(kv, NS_CFG, KEY_HEAT_MAX_A, d::kHeaterMaxAmps);
  setFloat(kv, NS_CFG, KEY_SKIN_T_MAX, d::kSkinCutout);
  kv.setU8(NS_CFG, KEY_SKIN_T_MAX_REV, d::kSkinCutoutRev);
  setFloat(kv, NS_CFG, KEY_AIR_T_MAX, d::kAirCutout);
  // The current firmware writes the telemetry periods to mb_cfg but reads
  // them from mb_gprs (finding PRB-34): kept, so that the NVS of a unit
  // initialised by either firmware is the same.
  kv.setI32(NS_CFG, KEY_ACT_PERIOD, d::kActuatingPeriodS);
  kv.setI32(NS_CFG, KEY_PHOTO_PERIOD, d::kPhototherapyPeriodS);
  kv.setI32(NS_CFG, KEY_STBY_PERIOD, d::kStandbyPeriodS);

  const char *const cal[] = {KEY_CAL_SK_LOW, KEY_CAL_SK_RNG, KEY_CAL_REF_RNG,
                             KEY_CAL_REF_LOW, KEY_FT_SKIN, KEY_FT_AIR};
  for (const char *key : cal) {
    setFloat(kv, NS_CAL, key, 0.0f);
  }

  kv.setStr(NS_WIFI, KEY_SSID, "");
  kv.setStr(NS_WIFI, KEY_PASSWORD, "");

  const char *const counters[] = {KEY_RT_STANDBY,      KEY_RT_CTRL,      KEY_RT_HEATER,
                                  KEY_RT_FAN,          KEY_RT_PHOTO,     KEY_RT_HUM,
                                  KEY_SVC_BASE_HEATER, KEY_SVC_BASE_FAN, KEY_SVC_BASE_HUM,
                                  KEY_SVC_BASE_PHOTO};
  for (const char *key : counters) {
    setFloat(kv, NS_RT, key, 0.0f);
  }
  const char *const epochs[] = {KEY_SVC_EPOCH_HEATER, KEY_SVC_EPOCH_FAN, KEY_SVC_EPOCH_HUM,
                                KEY_SVC_EPOCH_PHOTO};
  for (const char *key : epochs) {
    kv.setU32(NS_RT, key, 0);
  }

  kv.setU8(NS_STATE, KEY_PHOTO_ACTIVE, 0);
  kv.setU8(NS_STATE, KEY_ACTUATION, 0);
}

// migrateFromEEPROM(): the layout of the firmware that kept everything in one
// 512-byte blob. Offsets as in EEPROM.cpp:143-175.
bool migrateFromEeprom(KvStore &kv)
{
  constexpr size_t kSize       = 512;
  constexpr int MAGIC_OFFSET   = 10;
  constexpr uint8_t MAGIC_VAL  = 0xAB;
  constexpr int LANG           = 30;
  constexpr int SERIAL         = 40;
  constexpr int CTRL_ACTIVE    = 60;
  constexpr int PHOTO_ACTIVE   = 65;
  constexpr int CTRL_MODE      = 70;
  constexpr int CTRL_TEMP      = 80;
  constexpr int CTRL_HUM       = 90;
  constexpr int SK_LOW         = 100;
  constexpr int SK_RNG         = 110;
  constexpr int WIFI_SSID      = 115;
  constexpr int WIFI_PASS      = 145;
  constexpr int REF_RNG        = 170;
  constexpr int REF_LOW        = 180;
  constexpr int FT_SKIN        = 190;
  constexpr int FT_AIR         = 194;
  constexpr int TB_PROV        = 200;
  constexpr int TB_TOKEN       = 205;
  constexpr int STANDBY        = 226;
  constexpr int CTRL_TIME      = 230;
  constexpr int HEATER_TIME    = 234;
  constexpr int FAN_TIME       = 238;
  constexpr int PHOTO_TIME     = 242;
  constexpr int HUM_TIME       = 246;
  constexpr int FAN_PWM        = 254;
  constexpr int HEAT_MAX_A     = 258;
  constexpr int SKIN_T_MAX     = 262;
  constexpr int AIR_T_MAX      = 266;
  constexpr int ACT_PERIOD     = 270;
  constexpr int PHOTO_PERIOD   = 274;
  constexpr int STBY_PERIOD    = 278;
  constexpr int FAN_CTL_PWM    = 282;

  uint8_t buf[kSize] = {};
  size_t len         = sizeof(buf);
  if (kv.getBlob(NS_EEPROM, KEY_EEPROM_DATA, buf, &len) != KvStatus::Ok || len < kSize ||
      buf[MAGIC_OFFSET] != MAGIC_VAL) {
    return false;
  }
  auto rf = [&](int off) {
    float v;
    std::memcpy(&v, buf + off, sizeof(v));
    return v;
  };
  auto ri = [&](int off) {
    int32_t v;
    std::memcpy(&v, buf + off, sizeof(v));
    return v;
  };

  kv.setU8(NS_CFG, KEY_LANG, buf[LANG]);
  kv.setI32(NS_CFG, KEY_SERIAL, ri(SERIAL));
  kv.setU8(NS_CFG, KEY_CTRL_MODE, buf[CTRL_MODE]);
  setFloat(kv, NS_CFG, KEY_CTRL_TEMP, rf(CTRL_TEMP));
  kv.setU8(NS_CFG, KEY_CTRL_HUM, buf[CTRL_HUM]);
  kv.setI32(NS_CFG, KEY_FAN_PWR_SUPPLY_PWM, ri(FAN_PWM));
  setFloat(kv, NS_CFG, KEY_HEAT_MAX_A, rf(HEAT_MAX_A));
  setFloat(kv, NS_CFG, KEY_SKIN_T_MAX, rf(SKIN_T_MAX));
  setFloat(kv, NS_CFG, KEY_AIR_T_MAX, rf(AIR_T_MAX));
  kv.setI32(NS_CFG, KEY_FAN_CTL_PWM, ri(FAN_CTL_PWM));

  setFloat(kv, NS_CAL, KEY_CAL_SK_LOW, rf(SK_LOW));
  setFloat(kv, NS_CAL, KEY_CAL_SK_RNG, rf(SK_RNG));
  setFloat(kv, NS_CAL, KEY_CAL_REF_RNG, rf(REF_RNG));
  setFloat(kv, NS_CAL, KEY_CAL_REF_LOW, rf(REF_LOW));
  setFloat(kv, NS_CAL, KEY_FT_SKIN, rf(FT_SKIN));
  setFloat(kv, NS_CAL, KEY_FT_AIR, rf(FT_AIR));

  char ssid[31]  = {};
  char pass[26]  = {};
  char token[22] = {};
  std::memcpy(ssid, buf + WIFI_SSID, sizeof(ssid) - 1);
  std::memcpy(pass, buf + WIFI_PASS, sizeof(pass) - 1);
  std::memcpy(token, buf + TB_TOKEN, sizeof(token) - 1);
  kv.setStr(NS_WIFI, KEY_SSID, ssid);
  kv.setStr(NS_WIFI, KEY_PASSWORD, pass);

  kv.setU8(NS_GPRS, KEY_PROVISIONED, buf[TB_PROV]);
  kv.setStr(NS_GPRS, KEY_TOKEN, token);
  kv.setI32(NS_GPRS, KEY_ACT_PERIOD, ri(ACT_PERIOD));
  kv.setI32(NS_GPRS, KEY_PHOTO_PERIOD, ri(PHOTO_PERIOD));
  kv.setI32(NS_GPRS, KEY_STBY_PERIOD, ri(STBY_PERIOD));

  setFloat(kv, NS_RT, KEY_RT_STANDBY, rf(STANDBY));
  setFloat(kv, NS_RT, KEY_RT_CTRL, rf(CTRL_TIME));
  setFloat(kv, NS_RT, KEY_RT_HEATER, rf(HEATER_TIME));
  setFloat(kv, NS_RT, KEY_RT_FAN, rf(FAN_TIME));
  setFloat(kv, NS_RT, KEY_RT_PHOTO, rf(PHOTO_TIME));
  setFloat(kv, NS_RT, KEY_RT_HUM, rf(HUM_TIME));

  kv.setU8(NS_STATE, KEY_PHOTO_ACTIVE, buf[PHOTO_ACTIVE]);
  kv.setU8(NS_STATE, KEY_ACTUATION, buf[CTRL_ACTIVE]);

  kv.eraseNamespace(NS_EEPROM);
  return true;
}

// ---- Reading: recapVariables() ----------------------------------------------

void readConfig(KvStore &kv, DeviceSettings *s, SettingsLoadReport *r)
{
  s->language     = getU8Or(kv, NS_CFG, KEY_LANG, d::kLanguage);
  if (s->language >= NUM_LANGUAGES) {
    // Not a language: the default, as any other value out of range here. The
    // display rejects a CTRL,STATE whose language it does not know.
    s->language = d::kLanguage;
  }
  s->serialNumber = getI32Or(kv, NS_CFG, KEY_SERIAL, 0);
  s->controlMode  = getU8Or(kv, NS_CFG, KEY_CTRL_MODE, d::kControlMode);
  if (s->controlMode > 1) {
    // Neither skin (0) nor air (1): the default (finding PRB-35). The current
    // firmware keeps the value, and whatever is not 0 counts as air.
    s->controlMode = d::kControlMode;
    r->corrected |= FIELD_CTRL_MODE;
  }

  // The setpoint is checked against the range of the stored mode (finding
  // PRB-03/PRB-57). The current firmware checks the air range whatever the mode
  // and falls back to 32 (EEPROM.cpp:318-322), so a unit left in skin mode
  // with an air setpoint would resume skin control at it.
  const float fallback         = settingsDefaultSetpoint(s->controlMode);
  s->desiredControlTemperature = getFloatOr(kv, NS_CFG, KEY_CTRL_TEMP, fallback);
  if (!settingsSetpointInRange(s->controlMode, static_cast<double>(s->desiredControlTemperature))) {
    s->desiredControlTemperature = fallback;
    r->corrected |= FIELD_CTRL_TEMP;
  }
  s->desiredControlHumidity = getU8Or(kv, NS_CFG, KEY_CTRL_HUM, d::kHumiditySetpoint);
  if (s->desiredControlHumidity > 100) {
    // Not a relative humidity (finding PRB-35): the default. The same window as
    // an order of the display, 0 to 100. The current firmware keeps it.
    s->desiredControlHumidity = d::kHumiditySetpoint;
    r->corrected |= FIELD_CTRL_HUM;
  }

  s->fanPwrSupplyPwm = getI32Or(kv, NS_CFG, KEY_FAN_PWR_SUPPLY_PWM, d::kFanPwrSupplyPwm);
  if (s->fanPwrSupplyPwm <= 0 || s->fanPwrSupplyPwm > 255) {
    s->fanPwrSupplyPwm = d::kFanPwrSupplyPwm;
    r->corrected |= FIELD_FAN_PWR_PWM;
  }

  const float amps = getFloatOr(kv, NS_CFG, KEY_HEAT_MAX_A, d::kHeaterMaxAmps);
  s->heaterMaxPowerAmps =
      (std::isnan(amps) || amps <= 0.0f) ? d::kHeaterMaxAmps : amps;
  s->heaterMaxPowerAmps = runtime_config_sanitize_heater_amps(s->heaterMaxPowerAmps, d::kHeaterMaxAmps);
  if (s->heaterMaxPowerAmps != amps) {
    r->corrected |= FIELD_HEATER_AMPS;
  }

  const float skin = getFloatOr(kv, NS_CFG, KEY_SKIN_T_MAX, d::kSkinCutout);
  s->skinTemperatureSetMax = (std::isnan(skin) || skin <= 0.0f) ? d::kSkinCutout : skin;
  s->skinTemperatureSetMax = alarm_clamp_skin_cutout(s->skinTemperatureSetMax);
  if (s->skinTemperatureSetMax != skin) {
    r->corrected |= FIELD_SKIN_CUTOUT;
  }
  // A value somebody chose stays, as with the air; reported.
  r->skinCutoutNotAboveSetpointMax = s->skinTemperatureSetMax <= d::kSkinSetpointMax;

  const float air = getFloatOr(kv, NS_CFG, KEY_AIR_T_MAX, d::kAirCutout);
  s->airTemperatureSetMax = (std::isnan(air) || air <= 0.0f) ? d::kAirCutout : air;
  s->airTemperatureSetMax = alarm_clamp_air_cutout(s->airTemperatureSetMax);
  if (s->airTemperatureSetMax != air) {
    r->corrected |= FIELD_AIR_CUTOUT;
  }
  // A unit initialised by an older firmware keeps the cutout it stored (38):
  // raising a safety threshold on its own is what must not happen. Reported,
  // not migrated (EEPROM.cpp:352-374).
  r->airCutoutBelowSetpointMax = s->airTemperatureSetMax < d::kAirSetpointMax;

  s->fanCtlPwm = getI32Or(kv, NS_CFG, KEY_FAN_CTL_PWM, d::kFanCtlPwm);
  if (s->fanCtlPwm <= 0 || s->fanCtlPwm > 255) {
    s->fanCtlPwm = d::kFanCtlPwm;
    r->corrected |= FIELD_FAN_CTL_PWM;
  }
  s->fanHasSpeedFeedback = getU8Or(kv, NS_CFG, KEY_FAN_RPM_FEEDBACK, 0);
  s->fanPidEnabled       = getU8Or(kv, NS_CFG, KEY_FAN_PID_EN, d::kFanPidEnabled);
}

void readCalibration(KvStore &kv, DeviceSettings *s, SettingsLoadReport *r)
{
  s->rawSkinLow     = getFloatOr(kv, NS_CAL, KEY_CAL_SK_LOW, 0.0f);
  s->rawSkinRange   = getFloatOr(kv, NS_CAL, KEY_CAL_SK_RNG, 0.0f);
  s->referenceRange = getFloatOr(kv, NS_CAL, KEY_CAL_REF_RNG, 0.0f);
  s->referenceLow   = getFloatOr(kv, NS_CAL, KEY_CAL_REF_LOW, 0.0f);
  s->fineTuneSkin   = getFloatOr(kv, NS_CAL, KEY_FT_SKIN, 0.0f);
  if (std::isnan(s->fineTuneSkin)) {
    s->fineTuneSkin = 0.0f;
    r->corrected |= FIELD_FINE_TUNE_SKIN;
  }
  s->fineTuneAir = getFloatOr(kv, NS_CAL, KEY_FT_AIR, 0.0f);
  if (std::isnan(s->fineTuneAir)) {
    s->fineTuneAir = 0.0f;
    r->corrected |= FIELD_FINE_TUNE_AIR;
  }
  // A coefficient that is not a number (a damaged NVS) would give a skin
  // reading that is not a number either, taken as valid: the probe is read
  // as not calibrated instead, as with cal_ref_rng = 0 (the current firmware
  // uses the NaN; review of PR #62, B-7).
  if (!std::isfinite(s->rawSkinLow) || !std::isfinite(s->rawSkinRange) ||
      !std::isfinite(s->referenceRange) || !std::isfinite(s->referenceLow)) {
    s->rawSkinLow     = 0.0f;
    s->rawSkinRange   = 0.0f;
    s->referenceRange = 0.0f;
    s->referenceLow   = 0.0f;
    r->corrected |= FIELD_SKIN_CAL;
  }
  s->calibrationError = (s->referenceRange == 0.0f);
}

void readCounters(KvStore &kv, DeviceSettings *s)
{
  s->standbyTime            = getFloatOr(kv, NS_RT, KEY_RT_STANDBY, 0.0f);
  s->controlActiveTime      = getFloatOr(kv, NS_RT, KEY_RT_CTRL, 0.0f);
  s->heaterActiveTime       = getFloatOr(kv, NS_RT, KEY_RT_HEATER, 0.0f);
  s->fanActiveTime          = getFloatOr(kv, NS_RT, KEY_RT_FAN, 0.0f);
  s->phototherapyActiveTime = getFloatOr(kv, NS_RT, KEY_RT_PHOTO, 0.0f);
  s->humidifierActiveTime   = getFloatOr(kv, NS_RT, KEY_RT_HUM, 0.0f);
}

void readPeriods(KvStore &kv, DeviceSettings *s, SettingsLoadReport *r)
{
  struct Period {
    const char *key;
    int32_t def;
    int32_t *out;
    uint32_t field;
  };
  const Period periods[] = {
      {KEY_ACT_PERIOD, d::kActuatingPeriodS, &s->actuatingPeriod, FIELD_ACT_PERIOD},
      {KEY_PHOTO_PERIOD, d::kPhototherapyPeriodS, &s->phototherapyPeriod, FIELD_PHOTO_PERIOD},
      {KEY_STBY_PERIOD, d::kStandbyPeriodS, &s->standbyPeriod, FIELD_STBY_PERIOD},
  };
  for (const Period &p : periods) {
    const int32_t raw = getI32Or(kv, NS_GPRS, p.key, p.def);
    *p.out            = runtime_config_sanitize_period(raw, p.def);
    if (*p.out != raw) {
      r->corrected |= p.field;
    }
  }
}

void readState(KvStore &kv, bool restore_state, DeviceSettings *s, SettingsLoadReport *r)
{
  s->actuation    = getU8Or(kv, NS_STATE, KEY_ACTUATION, 0);
  s->phototherapy = getU8Or(kv, NS_STATE, KEY_PHOTO_ACTIVE, 0) != 0;

  // PWM seed of the lamp, valid only for the current target (EEPROM.cpp:459-474).
  s->phototherapyIntensity = 0;
  s->photoFirstRun         = true;
  const uint8_t seed       = getU8Or(kv, NS_STATE, KEY_PHOTO_PWM, 0);
  const uint16_t target    = getU16Or(kv, NS_STATE, KEY_PHOTO_PWM_TGT, 0);
  if (seed > 0 && target != d::kPhotoTargetMa) {
    r->photoSeedDiscarded = true;
  }
  if (seed > 0 && target == d::kPhotoTargetMa) {
    s->phototherapyIntensity = seed;
    s->photoFirstRun         = false;
  }

  // A cold boot does not resume the phototherapy (EEPROM.cpp:503-506).
  if (!restore_state && s->phototherapy) {
    s->phototherapy             = false;
    r->photoDroppedOnColdBoot = true;
  }

  s->restorePhotoMinutes = 0;
  if (s->phototherapy) {
    const bool was_active = getU8Or(kv, NS_PHOTO, KEY_PHOTO_TIMER_ACTIVE, 0) != 0;
    const int32_t minutes = getI32Or(kv, NS_PHOTO, KEY_PHOTO_TIMER_MINS, 0);
    if (was_active && minutes > 0) {
      s->restorePhotoMinutes = minutes;
    }
  }

  s->temperatureControl = false;
  s->humidityControl    = false;
  if (restore_state) {
    switch (s->actuation) {
    case 1: // ACTUATION_TEMPERATURE
      s->temperatureControl = true;
      break;
    case 2: // ACTUATION_HUMIDITY
      s->humidityControl = true;
      break;
    case 3: // ACTUATION_TEMP_AND_HUMIDITY
      s->temperatureControl = true;
      s->humidityControl    = true;
      break;
    default:
      break;
    }
  }
}

// Finding PRB-12. Every unit initialised before 2026-12-26, by either firmware,
// stored a skin cut-out of 37.5, the highest skin set point itself. It is
// raised to the new default once; KEY_SKIN_T_MAX_REV says it was looked at, so
// that a 37.5 written on purpose afterwards stays. Any other stored value was
// chosen by somebody and is not touched.
void raiseLegacySkinCutout(KvStore &kv, SettingsLoadReport *r)
{
  // Only on what was read for sure: with a read that failed, the mark of
  // "already looked at" would be written over a cut-out never looked at, and
  // the old 37.5 C would stay for good (found with finding PRB-132).
  uint8_t rev          = 0;
  const KvStatus got   = kv.getU8(NS_CFG, KEY_SKIN_T_MAX_REV, &rev);
  if (got == KvStatus::Error || (got == KvStatus::Ok && rev >= d::kSkinCutoutRev)) {
    return;
  }
  float stored     = 0.0f;
  size_t len       = sizeof(stored);
  const KvStatus c = kv.getBlob(NS_CFG, KEY_SKIN_T_MAX, &stored, &len);
  if (c == KvStatus::Error) {
    return;
  }
  if (c == KvStatus::Ok && len == sizeof(stored) && stored == d::kSkinCutoutLegacy) {
    setFloat(kv, NS_CFG, KEY_SKIN_T_MAX, d::kSkinCutout);
    r->skinCutoutRaised = true;
  }
  kv.setU8(NS_CFG, KEY_SKIN_T_MAX_REV, d::kSkinCutoutRev);
}

} // namespace

bool settingsSetpointInRange(uint8_t control_mode, double celsius)
{
  const double lo = control_mode ? d::kAirSetpointMin : d::kSkinSetpointMin;
  const double hi = control_mode ? d::kAirSetpointMax : d::kSkinSetpointMax;
  return celsius >= lo && celsius <= hi; // false for a NaN
}

float settingsDefaultSetpoint(uint8_t control_mode)
{
  return control_mode ? d::kAirSetpoint : d::kSkinSetpoint;
}

bool settingsRestoreAfterReset(bool power_on, bool brownout)
{
  return !power_on && !brownout;
}

SettingsLoadReport settingsLoad(KvStore &kv, bool restore_state, DeviceSettings *out)
{
  SettingsLoadReport report = {};
  report.restoreState       = restore_state;
  *out                      = DeviceSettings{};

  // initEEPROM(): the serial number the flasher may have written survives the
  // clearing of a first boot.
  bool initialized = kv.hasKey(NS_CFG, KEY_LANG);
  if (!initialized) {
    // hasKey() answers false to any failure of the store, not only to a key
    // that is not there. Taken as a first boot, a read that failed would
    // erase the calibration, the configuration and the stored state, the
    // lock of the heater with them (finding PRB-132). Asked again as a value,
    // the store tells the two apart: only a key that is missing is a first
    // boot. On an error nothing is erased or written, and what cannot be read
    // takes its default in memory.
    uint8_t lang = 0;
    if (kv.getU8(NS_CFG, KEY_LANG, &lang) == KvStatus::Error) {
      report.storeUnreadable = true;
      initialized            = true;
    }
  }
  const int32_t flashed_serial = getI32Or(kv, NS_CFG, KEY_SERIAL, -1);
  if (!initialized) {
    report.firstBoot = true;
    if (migrateFromEeprom(kv)) {
      report.migrated = true;
    } else {
      resetFlash(kv);
      writeDefaults(kv);
      if (flashed_serial >= 0) {
        kv.setI32(NS_CFG, KEY_SERIAL, flashed_serial);
        report.serialRestored = true;
      }
    }
  }

  if (!report.storeUnreadable) {
    raiseLegacySkinCutout(kv, &report);
  }
  readConfig(kv, out, &report);
  readCalibration(kv, out, &report);
  readCounters(kv, out);
  readPeriods(kv, out, &report);
  readState(kv, restore_state, out, &report);
  return report;
}
