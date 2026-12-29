// Settings of the motherBoard in NVS (incunest_dc_settings), step A2 of E1.2.
// The reference is the NVS of the bench V19 (10:BD:A3:53:74:50) as firmware
// 18.65.0 left it, read from its flash backup of 2026-12-11 with ESP-IDF's
// nvs_tool.py: namespaces, keys, NVS types and values (no secrets).
#include <unity.h>

#include <cmath>
#include <cstring>

#include "fake_kv_store.h"
#include "settings.h"
#include "settings_keys.h"

using namespace settings_keys;
using T = FakeKvStore::Type;

void setUp(void) {}
void tearDown(void) {}

namespace {

// mb_cfg, mb_cal, mb_rt, mb_state of the bench V19 under firmware 18.65.0.
void seedBenchV19(FakeKvStore &kv)
{
  kv.putU8(NS_CFG, KEY_LANG, 1);
  kv.putI32(NS_CFG, KEY_FAN_CTL_PWM, 130);
  kv.putU8(NS_CFG, KEY_FAN_PID_EN, 1);
  kv.putI32(NS_CFG, KEY_FAN_PWR_SUPPLY_PWM, 255);
  kv.putFloat(NS_CFG, KEY_HEAT_MAX_A, 9.5f);
  kv.putFloat(NS_CFG, KEY_SKIN_T_MAX, 37.5f);
  kv.putFloat(NS_CFG, KEY_AIR_T_MAX, 40.0f);
  kv.putI32(NS_CFG, KEY_ACT_PERIOD, 60);
  kv.putI32(NS_CFG, KEY_PHOTO_PERIOD, 180);
  kv.putI32(NS_CFG, KEY_STBY_PERIOD, 3600);
  kv.putU8(NS_CFG, KEY_CTRL_HUM, 50);
  kv.putU8(NS_CFG, KEY_CTRL_MODE, 1);
  kv.putFloat(NS_CFG, KEY_CTRL_TEMP, 34.8f);
  kv.putU8(NS_CFG, KEY_FAN_RPM_FEEDBACK, 0);
  kv.putU8(NS_CFG, "heater_test", 1);
  const char *const cal[] = {KEY_CAL_SK_LOW, KEY_CAL_SK_RNG, KEY_CAL_REF_RNG,
                             KEY_CAL_REF_LOW, KEY_FT_SKIN, KEY_FT_AIR};
  for (const char *k : cal) {
    kv.putFloat(NS_CAL, k, 0.0f);
  }
  kv.putFloat(NS_RT, KEY_RT_STANDBY, 104.25f);
  const char *const rt[] = {KEY_RT_CTRL, KEY_RT_HEATER, KEY_RT_FAN, KEY_RT_PHOTO, KEY_RT_HUM,
                            KEY_SVC_BASE_HEATER, KEY_SVC_BASE_FAN, KEY_SVC_BASE_HUM, KEY_SVC_BASE_PHOTO};
  for (const char *k : rt) {
    kv.putFloat(NS_RT, k, 0.0f);
  }
  const char *const ep[] = {KEY_SVC_EPOCH_HEATER, KEY_SVC_EPOCH_FAN, KEY_SVC_EPOCH_HUM,
                            KEY_SVC_EPOCH_PHOTO};
  for (const char *k : ep) {
    kv.putU32(NS_RT, k, 0);
  }
  kv.putU8(NS_STATE, KEY_ACTUATION, 0);
  kv.putU8(NS_STATE, KEY_PHOTO_ACTIVE, 0);
  kv.putU8(NS_STATE, KEY_PHOTO_PWM, 91);
  kv.putU16(NS_STATE, KEY_PHOTO_PWM_TGT, 450);
}

DeviceSettings s;

} // namespace

// ---- Finding PRB-132: a store that cannot be read is not a first boot -------

void test_a_store_that_cannot_be_read_is_not_a_first_boot(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putU8(NS_STATE, KEY_HEATER_LOCK, 0x01);
  const size_t entries = kv.entries.size();
  const int writes     = kv.writes;

  kv.fail_reads = true;
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_FALSE(r.firstBoot);
  TEST_ASSERT_TRUE(r.storeUnreadable);
  // Nothing erased, nothing written: the calibration, the configuration and
  // the lock of the heater are still there for the next start.
  TEST_ASSERT_EQUAL_size_t(entries, kv.entries.size());
  TEST_ASSERT_EQUAL_INT(writes, kv.writes);
  TEST_ASSERT_EQUAL_UINT8(0x01, kv.valueOf<uint8_t>(NS_STATE, KEY_HEATER_LOCK));

  // The next start, with the store working, reads it as it was.
  kv.fail_reads = false;
  const SettingsLoadReport again = settingsLoad(kv, false, &s);
  TEST_ASSERT_FALSE(again.firstBoot);
  TEST_ASSERT_FALSE(again.storeUnreadable);
  TEST_ASSERT_EQUAL_FLOAT(34.8f, s.desiredControlTemperature);
}

// A key that is missing is still a first boot.
void test_a_missing_key_is_still_a_first_boot(void)
{
  FakeKvStore kv;
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_TRUE(r.firstBoot);
  TEST_ASSERT_FALSE(r.storeUnreadable);
}

// ---- A2-01 / A2-04: the data of the current firmware, read as it is -------

void test_bench_v19_is_read_as_the_current_firmware_left_it(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  const SettingsLoadReport r = settingsLoad(kv, false, &s);

  TEST_ASSERT_FALSE(r.firstBoot);
  TEST_ASSERT_EQUAL_UINT32(0, r.corrected);
  TEST_ASSERT_EQUAL_UINT8(1, s.language);
  TEST_ASSERT_EQUAL_INT32(0, s.serialNumber); // never provisioned
  TEST_ASSERT_EQUAL_UINT8(1, s.controlMode);
  TEST_ASSERT_EQUAL_FLOAT(34.8f, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_UINT8(50, s.desiredControlHumidity);
  TEST_ASSERT_EQUAL_FLOAT(9.5f, s.heaterMaxPowerAmps);
  // The one value that is not read as it was left: the skin cut-out the
  // current firmware stored, 37.5, is raised to 38 (finding PRB-12).
  TEST_ASSERT_TRUE(r.skinCutoutRaised);
  TEST_ASSERT_FALSE(r.skinCutoutNotAboveSetpointMax);
  TEST_ASSERT_EQUAL_FLOAT(38.0f, s.skinTemperatureSetMax);
  TEST_ASSERT_EQUAL_FLOAT(40.0f, s.airTemperatureSetMax);
  TEST_ASSERT_EQUAL_INT32(130, s.fanCtlPwm);
  TEST_ASSERT_EQUAL_INT32(255, s.fanPwrSupplyPwm);
  TEST_ASSERT_EQUAL_UINT8(1, s.fanPidEnabled);
  TEST_ASSERT_TRUE(s.calibrationError); // all calibration values are 0
  TEST_ASSERT_EQUAL_FLOAT(104.25f, s.standbyTime);
  TEST_ASSERT_EQUAL_UINT8(91, s.phototherapyIntensity);
  TEST_ASSERT_FALSE(s.photoFirstRun);
  TEST_ASSERT_FALSE(r.airCutoutBelowSetpointMax);
}

void test_a_normal_boot_writes_nothing(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  // The first boot with this firmware raises the skin cut-out and notes it.
  settingsLoad(kv, true, &s);
  TEST_ASSERT_EQUAL_INT(2, kv.writes);
  settingsLoad(kv, true, &s);
  settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_INT(2, kv.writes);
}

// The periods live in mb_cfg on that unit but are read from mb_gprs (PRB-34):
// both firmwares end up on the defaults.
void test_a_stored_language_that_is_not_one_gives_the_default(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putU8(NS_CFG, KEY_LANG, 3);
  DeviceSettings s;
  settingsLoad(kv, true, &s);
  TEST_ASSERT_EQUAL_UINT8(3, s.language);
  kv.putU8(NS_CFG, KEY_LANG, 4);
  kv.writes = 0;
  settingsLoad(kv, true, &s);
  TEST_ASSERT_EQUAL_UINT8(settings_defaults::kLanguage, s.language);
  TEST_ASSERT_EQUAL_INT(0, kv.writes); // the stored value is left alone
}

// Finding PRB-35: a stored control mode or humidity set point that cannot be
// one gives the default, and the load says so.
void test_a_stored_mode_or_humidity_that_cannot_be_gives_the_default(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  DeviceSettings st;
  kv.putU8(NS_CFG, KEY_CTRL_MODE, 0); // skin
  kv.putU8(NS_CFG, KEY_CTRL_HUM, 100);
  SettingsLoadReport r = settingsLoad(kv, true, &st);
  TEST_ASSERT_EQUAL_UINT8(0, st.controlMode);
  TEST_ASSERT_EQUAL_UINT8(100, st.desiredControlHumidity);
  TEST_ASSERT_EQUAL_UINT32(0, r.corrected & (FIELD_CTRL_MODE | FIELD_CTRL_HUM));
  kv.putU8(NS_CFG, KEY_CTRL_HUM, 0);
  r = settingsLoad(kv, true, &st);
  TEST_ASSERT_EQUAL_UINT8(0, st.desiredControlHumidity);
  TEST_ASSERT_EQUAL_UINT32(0, r.corrected & FIELD_CTRL_HUM);

  kv.putU8(NS_CFG, KEY_CTRL_MODE, 2);
  kv.putU8(NS_CFG, KEY_CTRL_HUM, 101);
  kv.writes = 0;
  r = settingsLoad(kv, true, &st);
  TEST_ASSERT_EQUAL_UINT8(settings_defaults::kControlMode, st.controlMode);
  TEST_ASSERT_EQUAL_UINT8(settings_defaults::kHumiditySetpoint, st.desiredControlHumidity);
  TEST_ASSERT_EQUAL_UINT32(FIELD_CTRL_MODE | FIELD_CTRL_HUM,
                           r.corrected & (FIELD_CTRL_MODE | FIELD_CTRL_HUM));
  TEST_ASSERT_EQUAL_INT(0, kv.writes); // the stored values are left alone

  kv.putU8(NS_CFG, KEY_CTRL_MODE, 255);
  kv.putU8(NS_CFG, KEY_CTRL_HUM, 255);
  r = settingsLoad(kv, true, &st);
  TEST_ASSERT_EQUAL_UINT8(settings_defaults::kControlMode, st.controlMode);
  TEST_ASSERT_EQUAL_UINT8(settings_defaults::kHumiditySetpoint, st.desiredControlHumidity);
  // The set point is then checked in the window of the mode in use.
  TEST_ASSERT_TRUE(settingsSetpointInRange(st.controlMode,
                                           static_cast<double>(st.desiredControlTemperature)));
}

void test_periods_are_read_from_mb_gprs(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_INT32(60, s.actuatingPeriod);
  TEST_ASSERT_EQUAL_INT32(180, s.phototherapyPeriod);
  TEST_ASSERT_EQUAL_INT32(3600, s.standbyPeriod);

  kv.putI32(NS_GPRS, KEY_ACT_PERIOD, 120);
  kv.putI32(NS_GPRS, KEY_STBY_PERIOD, 5); // below 10 s
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_INT32(120, s.actuatingPeriod);
  TEST_ASSERT_EQUAL_INT32(3600, s.standbyPeriod);
  TEST_ASSERT_EQUAL_UINT32(FIELD_STBY_PERIOD, r.corrected);
}

// ---- First boot -------------------------------------------------------------

// Every key the first boot writes has the NVS type the current firmware gave
// it on the bench V19.
void test_first_boot_writes_the_types_of_the_current_firmware(void)
{
  FakeKvStore reference;
  seedBenchV19(reference);
  FakeKvStore kv;
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_TRUE(r.firstBoot);
  TEST_ASSERT_FALSE(r.migrated);

  // Every key written, except mb_wifi (not in the reference: its values are
  // secret), is on the bench V19 with the same type and size.
  int compared = 0;
  for (const auto &e : kv.entries) {
    if (e.first.first == NS_WIFI) {
      continue;
    }
    if (e.first.first == NS_CFG && e.first.second == KEY_SKIN_T_MAX_REV) {
      continue; // the one key the current firmware does not have (finding PRB-12)
    }
    auto it = reference.entries.find(e.first);
    if (it == reference.entries.end()) {
      TEST_FAIL_MESSAGE((e.first.first + ":" + e.first.second + " is not on the bench V19").c_str());
    }
    ++compared;
    if (it->second.type != e.second.type) {
      TEST_FAIL_MESSAGE((e.first.first + ":" + e.first.second + " has another type").c_str());
    }
    TEST_ASSERT_EQUAL_size_t(it->second.bytes.size(), e.second.bytes.size());
  }
  TEST_ASSERT_EQUAL_INT(35, compared); // 13 mb_cfg + 6 mb_cal + 14 mb_rt + 2 mb_state
}

void test_first_boot_defaults(void)
{
  FakeKvStore kv;
  settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>(NS_CFG, KEY_LANG));
  TEST_ASSERT_EQUAL_FLOAT(32.0f, kv.floatOf(NS_CFG, KEY_CTRL_TEMP));
  TEST_ASSERT_EQUAL_UINT8(60, kv.valueOf<uint8_t>(NS_CFG, KEY_CTRL_HUM));
  TEST_ASSERT_EQUAL_FLOAT(40.0f, kv.floatOf(NS_CFG, KEY_AIR_T_MAX));
  TEST_ASSERT_EQUAL_FLOAT(38.0f, kv.floatOf(NS_CFG, KEY_SKIN_T_MAX));
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>(NS_CFG, KEY_SKIN_T_MAX_REV));
  TEST_ASSERT_EQUAL_FLOAT(9.5f, kv.floatOf(NS_CFG, KEY_HEAT_MAX_A));
  TEST_ASSERT_TRUE(kv.has(NS_WIFI, KEY_SSID, T::Str));
  TEST_ASSERT_FALSE(kv.has(NS_CFG, KEY_SERIAL, T::I32));
  TEST_ASSERT_EQUAL_FLOAT(32.0f, s.desiredControlTemperature);
  TEST_ASSERT_TRUE(s.calibrationError);
}

// A unit without mb_cfg:lang loses what was in mb_wifi, as with the current
// firmware: its resetFlash() clears that namespace too.
void test_first_boot_clears_mb_wifi(void)
{
  FakeKvStore kv;
  kv.putStr(NS_WIFI, KEY_SSID, "bench");
  settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_UINT8(1, kv.entries.at({NS_WIFI, KEY_SSID}).bytes.size()); // ""
}

void test_first_boot_keeps_the_serial_of_the_flasher(void)
{
  FakeKvStore kv;
  kv.putI32(NS_CFG, KEY_SERIAL, 317);
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_TRUE(r.serialRestored);
  TEST_ASSERT_EQUAL_INT32(317, s.serialNumber);
}

void test_first_boot_migrates_the_legacy_eeprom_blob(void)
{
  uint8_t blob[512] = {};
  blob[10]          = 0xAB;
  blob[30]          = 2; // FRENCH
  const int32_t serial = 42;
  std::memcpy(blob + 40, &serial, 4);
  const float temp = 36.5f;
  std::memcpy(blob + 80, &temp, 4);
  const float air = 38.0f;
  std::memcpy(blob + 266, &air, 4);
  FakeKvStore kv;
  kv.putBlob(NS_EEPROM, KEY_EEPROM_DATA, blob, sizeof(blob));

  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_TRUE(r.migrated);
  TEST_ASSERT_EQUAL_UINT8(2, s.language);
  TEST_ASSERT_EQUAL_INT32(42, s.serialNumber);
  TEST_ASSERT_EQUAL_FLOAT(36.5f, s.desiredControlTemperature);
  TEST_ASSERT_EQUAL_FLOAT(38.0f, s.airTemperatureSetMax);
  TEST_ASSERT_FALSE(kv.hasKey(NS_EEPROM, KEY_EEPROM_DATA));
}

void test_a_legacy_blob_without_magic_is_not_migrated(void)
{
  uint8_t blob[512] = {};
  FakeKvStore kv;
  kv.putBlob(NS_EEPROM, KEY_EEPROM_DATA, blob, sizeof(blob));
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_TRUE(r.firstBoot);
  TEST_ASSERT_FALSE(r.migrated);
}

// ---- (S) A2-05: thermal cutouts read from NVS are bounded ---------------------

void test_cutouts_above_the_ceiling_are_clamped_to_40(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putFloat(NS_CFG, KEY_AIR_T_MAX, 45.0f);
  kv.putFloat(NS_CFG, KEY_SKIN_T_MAX, 45.0f);
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_FLOAT(40.0f, s.airTemperatureSetMax);
  TEST_ASSERT_EQUAL_FLOAT(40.0f, s.skinTemperatureSetMax);
  TEST_ASSERT_EQUAL_UINT32(FIELD_AIR_CUTOUT | FIELD_SKIN_CUTOUT, r.corrected);
  // Corrected in memory, the values in NVS untouched: the one write is the
  // note that the skin cut-out was looked at (KEY_SKIN_T_MAX_REV).
  TEST_ASSERT_EQUAL_INT(1, kv.writes);
  TEST_ASSERT_EQUAL_FLOAT(45.0f, kv.floatOf(NS_CFG, KEY_SKIN_T_MAX));
}

void test_cutouts_nan_or_not_positive_take_the_defaults(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putFloat(NS_CFG, KEY_AIR_T_MAX, NAN);
  kv.putFloat(NS_CFG, KEY_SKIN_T_MAX, 0.0f);
  settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_FLOAT(40.0f, s.airTemperatureSetMax);
  TEST_ASSERT_EQUAL_FLOAT(38.0f, s.skinTemperatureSetMax);

  kv.putFloat(NS_CFG, KEY_AIR_T_MAX, -3.0f);
  kv.putFloat(NS_CFG, KEY_SKIN_T_MAX, NAN);
  settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_FLOAT(40.0f, s.airTemperatureSetMax);
  TEST_ASSERT_EQUAL_FLOAT(38.0f, s.skinTemperatureSetMax);
}

// ---- (S) A2-06: a stored 38 °C air cutout stays, and is reported --------------

void test_air_cutout_38_is_kept_and_reported(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putFloat(NS_CFG, KEY_AIR_T_MAX, 38.0f);
  kv.putU8(NS_CFG, KEY_SKIN_T_MAX_REV, 1); // not the first boot with this firmware
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_FLOAT(38.0f, s.airTemperatureSetMax);
  TEST_ASSERT_TRUE(r.airCutoutBelowSetpointMax);
  TEST_ASSERT_EQUAL_UINT32(0, r.corrected);
  TEST_ASSERT_EQUAL_INT(0, kv.writes);
}

// ---- (S) A2-07: a corrupt setpoint falls back to the air preset ---------------

void test_corrupt_setpoint_falls_back_to_32(void)
{
  const float bad[] = {NAN, 45.0f, 29.9f, 39.1f};
  for (float v : bad) {
    FakeKvStore kv;
    seedBenchV19(kv);
    kv.putFloat(NS_CFG, KEY_CTRL_TEMP, v);
    const SettingsLoadReport r = settingsLoad(kv, false, &s);
    TEST_ASSERT_EQUAL_FLOAT(32.0f, s.desiredControlTemperature);
    TEST_ASSERT_EQUAL_UINT32(FIELD_CTRL_TEMP, r.corrected);
  }
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putFloat(NS_CFG, KEY_CTRL_TEMP, 39.0f); // the edge is valid
  settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_FLOAT(39.0f, s.desiredControlTemperature);
}

// Findings PRB-03 and PRB-57: a unit left in skin mode is checked against the skin
// window, 35 to 37.5, and falls back to the skin set point.
void test_setpoint_is_checked_against_the_window_of_the_stored_mode(void)
{
  const float bad[] = {NAN, 32.0f, 34.9f, 37.6f, 38.0f, 39.0f};
  for (float v : bad) {
    FakeKvStore kv;
    seedBenchV19(kv);
    kv.putU8(NS_CFG, KEY_CTRL_MODE, 0);
    kv.putFloat(NS_CFG, KEY_CTRL_TEMP, v);
    const SettingsLoadReport r = settingsLoad(kv, false, &s);
    TEST_ASSERT_EQUAL_FLOAT(36.5f, s.desiredControlTemperature);
    TEST_ASSERT_EQUAL_UINT32(FIELD_CTRL_TEMP, r.corrected);
  }
  const float good[] = {35.0f, 36.5f, 37.5f};
  for (float v : good) {
    FakeKvStore kv;
    seedBenchV19(kv);
    kv.putU8(NS_CFG, KEY_CTRL_MODE, 0);
    kv.putFloat(NS_CFG, KEY_CTRL_TEMP, v);
    const SettingsLoadReport r = settingsLoad(kv, false, &s);
    TEST_ASSERT_EQUAL_FLOAT(v, s.desiredControlTemperature);
    TEST_ASSERT_EQUAL_UINT32(0, r.corrected);
  }
  // No stored set point at all, in skin mode.
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putU8(NS_CFG, KEY_CTRL_MODE, 0);
  kv.putI32(NS_CFG, KEY_CTRL_TEMP, 36); // another type: not read
  settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_FLOAT(36.5f, s.desiredControlTemperature);

  TEST_ASSERT_TRUE(settingsSetpointInRange(1, 30.0));
  TEST_ASSERT_TRUE(settingsSetpointInRange(1, 39.0));
  TEST_ASSERT_FALSE(settingsSetpointInRange(1, 39.01));
  TEST_ASSERT_FALSE(settingsSetpointInRange(1, static_cast<double>(NAN)));
  TEST_ASSERT_FALSE(settingsSetpointInRange(0, static_cast<double>(NAN)));
  TEST_ASSERT_EQUAL_FLOAT(32.0f, settingsDefaultSetpoint(1));
  TEST_ASSERT_EQUAL_FLOAT(36.5f, settingsDefaultSetpoint(0));
}

// ---- (S) finding PRB-12: the skin cut-out is above the highest skin set point ----

void test_the_default_cutouts_are_above_the_highest_set_points(void)
{
  namespace d = settings_defaults;
  TEST_ASSERT_TRUE(d::kSkinCutout > d::kSkinSetpointMax);
  TEST_ASSERT_TRUE(d::kAirCutout > d::kAirSetpointMax);
  // With the 0.2 C the skin cut-out needs to go back, the unit can still
  // leave it without going under the highest set point.
  TEST_ASSERT_TRUE(d::kSkinCutout - 0.2f > d::kSkinSetpointMax);
  TEST_ASSERT_TRUE(d::kSkinCutout <= 40.0f); // IEC 60601-2-19 201.15.4.2.1 bb
  // A unit that has just written its defaults reads them back as they are.
  FakeKvStore kv;
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_TRUE(r.firstBoot);
  TEST_ASSERT_FALSE(r.skinCutoutRaised);
  TEST_ASSERT_FALSE(r.skinCutoutNotAboveSetpointMax);
  TEST_ASSERT_EQUAL_FLOAT(d::kSkinCutout, s.skinTemperatureSetMax);
}

void test_the_old_skin_cutout_is_raised_once(void)
{
  FakeKvStore kv;
  seedBenchV19(kv); // 37.5, as every unit until 2026-12-26
  SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_TRUE(r.skinCutoutRaised);
  TEST_ASSERT_EQUAL_UINT32(0, r.corrected);
  TEST_ASSERT_EQUAL_FLOAT(38.0f, kv.floatOf(NS_CFG, KEY_SKIN_T_MAX));
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>(NS_CFG, KEY_SKIN_T_MAX_REV));

  r = settingsLoad(kv, false, &s);
  TEST_ASSERT_FALSE(r.skinCutoutRaised);
  TEST_ASSERT_EQUAL_FLOAT(38.0f, s.skinTemperatureSetMax);

  // 37.5 written on purpose afterwards stays, and is reported.
  kv.putFloat(NS_CFG, KEY_SKIN_T_MAX, 37.5f);
  r = settingsLoad(kv, false, &s);
  TEST_ASSERT_FALSE(r.skinCutoutRaised);
  TEST_ASSERT_TRUE(r.skinCutoutNotAboveSetpointMax);
  TEST_ASSERT_EQUAL_FLOAT(37.5f, s.skinTemperatureSetMax);
  TEST_ASSERT_EQUAL_FLOAT(37.5f, kv.floatOf(NS_CFG, KEY_SKIN_T_MAX));
}

void test_a_skin_cutout_somebody_chose_is_not_raised(void)
{
  const float chosen[] = {36.0f, 37.4f, 37.6f, 39.0f};
  for (float v : chosen) {
    FakeKvStore kv;
    seedBenchV19(kv);
    kv.putFloat(NS_CFG, KEY_SKIN_T_MAX, v);
    const SettingsLoadReport r = settingsLoad(kv, false, &s);
    TEST_ASSERT_FALSE(r.skinCutoutRaised);
    TEST_ASSERT_EQUAL_FLOAT(v, s.skinTemperatureSetMax);
    TEST_ASSERT_EQUAL_FLOAT(v, kv.floatOf(NS_CFG, KEY_SKIN_T_MAX));
    TEST_ASSERT_EQUAL(v <= 37.5f, r.skinCutoutNotAboveSetpointMax);
    TEST_ASSERT_EQUAL_INT(1, kv.writes); // only the note that it was looked at
  }
}

void test_the_skin_cutout_of_a_legacy_blob_is_raised_too(void)
{
  uint8_t blob[512] = {};
  blob[10]          = 0xAB;
  const float skin  = 37.5f;
  std::memcpy(blob + 262, &skin, 4);
  FakeKvStore kv;
  kv.putBlob(NS_EEPROM, KEY_EEPROM_DATA, blob, sizeof(blob));
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_TRUE(r.migrated);
  TEST_ASSERT_TRUE(r.skinCutoutRaised);
  TEST_ASSERT_EQUAL_FLOAT(38.0f, s.skinTemperatureSetMax);
}

// A value stored with another type is not read (NVS types are strict).
void test_a_value_with_another_type_is_ignored(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putI32(NS_CFG, KEY_CTRL_TEMP, 36);
  settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_FLOAT(32.0f, s.desiredControlTemperature);
}

void test_other_ranges(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putI32(NS_CFG, KEY_FAN_CTL_PWM, 0);
  kv.putI32(NS_CFG, KEY_FAN_PWR_SUPPLY_PWM, 256);
  kv.putFloat(NS_CFG, KEY_HEAT_MAX_A, 13.0f); // above 12 A
  kv.putFloat(NS_CAL, KEY_FT_SKIN, NAN);
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_EQUAL_INT32(130, s.fanCtlPwm);
  TEST_ASSERT_EQUAL_INT32(255, s.fanPwrSupplyPwm);
  TEST_ASSERT_EQUAL_FLOAT(9.5f, s.heaterMaxPowerAmps);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, s.fineTuneSkin);
  TEST_ASSERT_EQUAL_UINT32(FIELD_FAN_CTL_PWM | FIELD_FAN_PWR_PWM | FIELD_HEATER_AMPS |
                               FIELD_FINE_TUNE_SKIN,
                           r.corrected);
}

// ---- (S) A2-08 / A2-09: what a reset restores ----------------------------------

void test_restore_rule(void)
{
  TEST_ASSERT_FALSE(settingsRestoreAfterReset(true, false));  // power-on
  TEST_ASSERT_FALSE(settingsRestoreAfterReset(false, true));  // brownout
  TEST_ASSERT_TRUE(settingsRestoreAfterReset(false, false));  // panic, WDT, software...
}

void test_cold_boot_restores_nothing(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putU8(NS_STATE, KEY_ACTUATION, 3);
  kv.putU8(NS_STATE, KEY_PHOTO_ACTIVE, 1);
  kv.putU8(NS_PHOTO, KEY_PHOTO_TIMER_ACTIVE, 1);
  kv.putI32(NS_PHOTO, KEY_PHOTO_TIMER_MINS, 90);
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_FALSE(s.temperatureControl);
  TEST_ASSERT_FALSE(s.humidityControl);
  TEST_ASSERT_FALSE(s.phototherapy);
  TEST_ASSERT_TRUE(r.photoDroppedOnColdBoot);
  TEST_ASSERT_EQUAL_INT32(0, s.restorePhotoMinutes);
}

void test_reset_after_a_failure_restores_the_therapy(void)
{
  const struct {
    uint8_t actuation;
    bool temp;
    bool hum;
  } cases[] = {{0, false, false}, {1, true, false}, {2, false, true}, {3, true, true}, {7, false, false}};
  for (const auto &c : cases) {
    FakeKvStore kv;
    seedBenchV19(kv);
    kv.putU8(NS_STATE, KEY_ACTUATION, c.actuation);
    settingsLoad(kv, true, &s);
    TEST_ASSERT_EQUAL(c.temp, s.temperatureControl);
    TEST_ASSERT_EQUAL(c.hum, s.humidityControl);
  }
}

// ---- A2-10: phototherapy timer ---------------------------------------------------

void test_photo_timer_resumes_only_if_it_was_running(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putU8(NS_STATE, KEY_PHOTO_ACTIVE, 1);
  kv.putU8(NS_PHOTO, KEY_PHOTO_TIMER_ACTIVE, 1);
  kv.putI32(NS_PHOTO, KEY_PHOTO_TIMER_MINS, 90);
  settingsLoad(kv, true, &s);
  TEST_ASSERT_TRUE(s.phototherapy);
  TEST_ASSERT_EQUAL_INT32(90, s.restorePhotoMinutes);

  kv.putU8(NS_PHOTO, KEY_PHOTO_TIMER_ACTIVE, 0); // cancelled by hand
  settingsLoad(kv, true, &s);
  TEST_ASSERT_TRUE(s.phototherapy);
  TEST_ASSERT_EQUAL_INT32(0, s.restorePhotoMinutes);
}

void test_photo_seed_of_another_target_is_discarded(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putU16(NS_STATE, KEY_PHOTO_PWM_TGT, 270);
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_TRUE(r.photoSeedDiscarded);
  TEST_ASSERT_EQUAL_UINT8(0, s.phototherapyIntensity);
  TEST_ASSERT_TRUE(s.photoFirstRun);
}

// A skin calibration coefficient that is not a number (damaged NVS): the
// probe is read as not calibrated, never with a NaN (review of PR #62, B-7).
void test_a_skin_calibration_that_is_not_a_number_is_no_calibration(void)
{
  FakeKvStore kv;
  seedBenchV19(kv);
  kv.putFloat(NS_CAL, KEY_CAL_SK_LOW, 1000.0f);
  kv.putFloat(NS_CAL, KEY_CAL_SK_RNG, NAN);
  kv.putFloat(NS_CAL, KEY_CAL_REF_RNG, 10.0f);
  kv.putFloat(NS_CAL, KEY_CAL_REF_LOW, 30.0f);
  kv.putU8(NS_CFG, KEY_SKIN_T_MAX_REV, 1); // not the first boot with this firmware
  const SettingsLoadReport r = settingsLoad(kv, false, &s);
  TEST_ASSERT_TRUE(r.corrected & FIELD_SKIN_CAL);
  TEST_ASSERT_TRUE(s.calibrationError);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, s.rawSkinRange);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, s.referenceRange);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, s.rawSkinLow);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, s.referenceLow);
  TEST_ASSERT_EQUAL(0, kv.writes); // the stored values are not touched
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_a_store_that_cannot_be_read_is_not_a_first_boot);
  RUN_TEST(test_a_missing_key_is_still_a_first_boot);
  RUN_TEST(test_bench_v19_is_read_as_the_current_firmware_left_it);
  RUN_TEST(test_a_skin_calibration_that_is_not_a_number_is_no_calibration);
  RUN_TEST(test_a_normal_boot_writes_nothing);
  RUN_TEST(test_periods_are_read_from_mb_gprs);
  RUN_TEST(test_first_boot_writes_the_types_of_the_current_firmware);
  RUN_TEST(test_first_boot_defaults);
  RUN_TEST(test_first_boot_clears_mb_wifi);
  RUN_TEST(test_first_boot_keeps_the_serial_of_the_flasher);
  RUN_TEST(test_first_boot_migrates_the_legacy_eeprom_blob);
  RUN_TEST(test_a_legacy_blob_without_magic_is_not_migrated);
  RUN_TEST(test_cutouts_above_the_ceiling_are_clamped_to_40);
  RUN_TEST(test_cutouts_nan_or_not_positive_take_the_defaults);
  RUN_TEST(test_air_cutout_38_is_kept_and_reported);
  RUN_TEST(test_corrupt_setpoint_falls_back_to_32);
  RUN_TEST(test_setpoint_is_checked_against_the_window_of_the_stored_mode);
  RUN_TEST(test_the_default_cutouts_are_above_the_highest_set_points);
  RUN_TEST(test_the_old_skin_cutout_is_raised_once);
  RUN_TEST(test_a_skin_cutout_somebody_chose_is_not_raised);
  RUN_TEST(test_the_skin_cutout_of_a_legacy_blob_is_raised_too);
  RUN_TEST(test_a_value_with_another_type_is_ignored);
  RUN_TEST(test_a_stored_language_that_is_not_one_gives_the_default);
  RUN_TEST(test_a_stored_mode_or_humidity_that_cannot_be_gives_the_default);
  RUN_TEST(test_other_ranges);
  RUN_TEST(test_restore_rule);
  RUN_TEST(test_cold_boot_restores_nothing);
  RUN_TEST(test_reset_after_a_failure_restores_the_therapy);
  RUN_TEST(test_photo_timer_resumes_only_if_it_was_running);
  RUN_TEST(test_photo_seed_of_another_target_is_discarded);
  return UNITY_END();
}
