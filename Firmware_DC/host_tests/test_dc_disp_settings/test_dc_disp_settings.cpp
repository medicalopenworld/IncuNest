// What the display keeps in its NVS (stage D6, disp_settings of
// incunest_dc_display_logic): same namespace, keys and types as the current
// display, and its hum_en policy (Firmware/Display_HMI/test/test_hum_en_policy,
// same cases).
#include <unity.h>

#include "control_types.h"
#include "disp_settings.h"
#include "fake_kv_store.h"

using Type = FakeKvStore::Type;

void setUp(void) {}
void tearDown(void) {}

// ---- hum_en policy of the current display ---------------------------------------

void test_forces_on_existing_unit_with_it_off(void)
{
  const DispHumEnBoot r = dispHumEnOnBoot(false, true, 0);
  TEST_ASSERT_EQUAL_UINT8(1, r.value);
  TEST_ASSERT_TRUE(r.write);
}

void test_forces_on_existing_unit_without_key(void)
{
  const DispHumEnBoot r = dispHumEnOnBoot(false, false, 0);
  TEST_ASSERT_EQUAL_UINT8(1, r.value);
  TEST_ASSERT_TRUE(r.write);
}

void test_respects_user_off_after_forcing(void)
{
  const DispHumEnBoot r = dispHumEnOnBoot(true, true, 0);
  TEST_ASSERT_EQUAL_UINT8(0, r.value);
  TEST_ASSERT_FALSE(r.write);
}

void test_keeps_on_after_forcing(void)
{
  const DispHumEnBoot r = dispHumEnOnBoot(true, true, 1);
  TEST_ASSERT_EQUAL_UINT8(1, r.value);
  TEST_ASSERT_FALSE(r.write);
}

void test_default_is_on_when_key_missing(void)
{
  const DispHumEnBoot r = dispHumEnOnBoot(true, false, 0);
  TEST_ASSERT_EQUAL_UINT8(1, r.value);
  TEST_ASSERT_FALSE(r.write);
  TEST_ASSERT_EQUAL_UINT8(1, kDispHumEnDefault);
}

// ---- Loading at start ----------------------------------------------------------------

void test_empty_nvs_gets_lang_and_the_humidity_mark_once(void)
{
  FakeKvStore kv;
  DispSettingsLoad l = dispSettingsLoad(kv);
  TEST_ASSERT_EQUAL_UINT8(ENGLISH, l.settings.language);
  TEST_ASSERT_TRUE(l.settings.humidity_enabled);
  TEST_ASSERT_TRUE(l.settings.service_reminder);
  TEST_ASSERT_EQUAL_INT(3, l.writes);
  TEST_ASSERT_EQUAL_INT(0, l.write_errors);
  // With the types of Arduino Preferences (putUChar): u8.
  TEST_ASSERT_TRUE(kv.has("hmi_cfg", "lang", Type::U8));
  TEST_ASSERT_TRUE(kv.has("hmi_cfg", "hum_en", Type::U8));
  TEST_ASSERT_TRUE(kv.has("hmi_cfg", "hum_en_frc", Type::U8));
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>("hmi_cfg", "lang"));
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>("hmi_cfg", "hum_en"));
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>("hmi_cfg", "hum_en_frc"));
  // svc_en is not written until the operator touches it.
  TEST_ASSERT_FALSE(kv.hasKey("hmi_cfg", "svc_en"));

  // The second start writes nothing.
  kv.writes = 0;
  l = dispSettingsLoad(kv);
  TEST_ASSERT_EQUAL_INT(0, l.writes);
  TEST_ASSERT_EQUAL_INT(0, kv.writes);
}

void test_a_display_coming_from_the_current_firmware_keeps_its_settings(void)
{
  FakeKvStore kv;
  kv.putU8("hmi_cfg", "lang", PORTUGUESE);
  kv.putU8("hmi_cfg", "hum_en", 0);
  kv.putU8("hmi_cfg", "hum_en_frc", 1);
  kv.putU8("hmi_cfg", "svc_en", 0);
  kv.putU8("hmi_cfg", "dark_mode", 1);
  kv.putU8("hmi_cfg", "serial", 7);
  const size_t before = kv.entries.size();
  const DispSettingsLoad l = dispSettingsLoad(kv);
  TEST_ASSERT_EQUAL_UINT8(PORTUGUESE, l.settings.language);
  TEST_ASSERT_FALSE(l.settings.humidity_enabled);
  TEST_ASSERT_FALSE(l.settings.service_reminder);
  TEST_ASSERT_EQUAL_INT(0, l.writes);
  TEST_ASSERT_EQUAL_INT(0, kv.writes);
  TEST_ASSERT_EQUAL_size_t(before, kv.entries.size());
}

void test_a_unit_without_the_mark_gets_humidity_enabled_once(void)
{
  FakeKvStore kv;
  kv.putU8("hmi_cfg", "lang", SPANISH);
  kv.putU8("hmi_cfg", "hum_en", 0);
  DispSettingsLoad l = dispSettingsLoad(kv);
  TEST_ASSERT_TRUE(l.settings.humidity_enabled);
  TEST_ASSERT_EQUAL_INT(2, l.writes);
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>("hmi_cfg", "hum_en"));
  // The operator disables it afterwards: it stays disabled.
  TEST_ASSERT_EQUAL(KvStatus::Ok, dispSettingsStore(kv, DispSettingKey::HumidityEnabled, 0));
  l = dispSettingsLoad(kv);
  TEST_ASSERT_FALSE(l.settings.humidity_enabled);
  TEST_ASSERT_EQUAL_INT(0, l.writes);
}

void test_a_language_out_of_range_or_of_another_type_gives_the_default(void)
{
  FakeKvStore kv;
  kv.putU8("hmi_cfg", "lang", NUM_LANGUAGES);
  kv.putU8("hmi_cfg", "hum_en_frc", 1);
  DispSettingsLoad l = dispSettingsLoad(kv);
  TEST_ASSERT_EQUAL_UINT8(kDispLangDefault, l.settings.language);
  TEST_ASSERT_EQUAL_INT(0, l.writes); // left alone: the key exists

  FakeKvStore other;
  other.putI32("hmi_cfg", "lang", SPANISH);
  other.putU8("hmi_cfg", "hum_en_frc", 1);
  l = dispSettingsLoad(other);
  TEST_ASSERT_EQUAL_UINT8(kDispLangDefault, l.settings.language);
  TEST_ASSERT_EQUAL_INT(0, l.writes);
  TEST_ASSERT_TRUE(other.has("hmi_cfg", "lang", Type::I32));
}

void test_a_store_that_fails_still_gives_usable_settings(void)
{
  FakeKvStore kv;
  kv.fail_writes = true;
  const DispSettingsLoad l = dispSettingsLoad(kv);
  TEST_ASSERT_EQUAL_UINT8(kDispLangDefault, l.settings.language);
  TEST_ASSERT_TRUE(l.settings.humidity_enabled);
  TEST_ASSERT_EQUAL_INT(3, l.writes);
  TEST_ASSERT_EQUAL_INT(3, l.write_errors);
}

// ---- Storing --------------------------------------------------------------------------

void test_store_writes_one_u8_key(void)
{
  FakeKvStore kv;
  TEST_ASSERT_EQUAL(KvStatus::Ok, dispSettingsStore(kv, DispSettingKey::Language, FRENCH));
  TEST_ASSERT_EQUAL(KvStatus::Ok, dispSettingsStore(kv, DispSettingKey::HumidityEnabled, 7));
  TEST_ASSERT_EQUAL(KvStatus::Ok, dispSettingsStore(kv, DispSettingKey::ServiceReminder, 0));
  TEST_ASSERT_EQUAL_INT(3, kv.writes);
  TEST_ASSERT_TRUE(kv.has("hmi_cfg", "lang", Type::U8));
  TEST_ASSERT_EQUAL_UINT8(FRENCH, kv.valueOf<uint8_t>("hmi_cfg", "lang"));
  TEST_ASSERT_EQUAL_UINT8(1, kv.valueOf<uint8_t>("hmi_cfg", "hum_en"));
  TEST_ASSERT_EQUAL_UINT8(0, kv.valueOf<uint8_t>("hmi_cfg", "svc_en"));
}

void test_store_refuses_a_language_out_of_range(void)
{
  FakeKvStore kv;
  TEST_ASSERT_EQUAL(KvStatus::Error, dispSettingsStore(kv, DispSettingKey::Language, NUM_LANGUAGES));
  TEST_ASSERT_EQUAL_INT(0, kv.writes);
  kv.fail_writes = true;
  TEST_ASSERT_EQUAL(KvStatus::Error, dispSettingsStore(kv, DispSettingKey::Language, SPANISH));
}

// ---- The humidity panel and its switch ----------------------------------------------

void test_a_running_humidifier_is_always_on_the_screen(void)
{
  TEST_ASSERT_TRUE(dispHumidityPanelVisible(true, false, false));
  TEST_ASSERT_TRUE(dispHumidityPanelVisible(true, true, true));
  TEST_ASSERT_FALSE(dispHumidityPanelVisible(false, false, false));
  TEST_ASSERT_FALSE(dispHumidityPanelVisible(false, true, false));
  TEST_ASSERT_TRUE(dispHumidityPanelVisible(false, true, true));
  // Without a state the last word of the board is not known: the setting rules.
  TEST_ASSERT_FALSE(dispHumidityPanelVisible(false, false, true));
}

void test_disabling_is_refused_while_the_humidity_runs(void)
{
  TEST_ASSERT_EQUAL(DispHumEnChange::Ok, dispHumEnChangeAllowed(true, false, false));
  TEST_ASSERT_EQUAL(DispHumEnChange::Ok, dispHumEnChangeAllowed(true, true, true));
  TEST_ASSERT_EQUAL(DispHumEnChange::Ok, dispHumEnChangeAllowed(false, true, false));
  TEST_ASSERT_EQUAL(DispHumEnChange::HumidityRunning, dispHumEnChangeAllowed(false, true, true));
  TEST_ASSERT_EQUAL(DispHumEnChange::NoState, dispHumEnChangeAllowed(false, false, false));
  TEST_ASSERT_EQUAL(DispHumEnChange::NoState, dispHumEnChangeAllowed(false, false, true));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_forces_on_existing_unit_with_it_off);
  RUN_TEST(test_forces_on_existing_unit_without_key);
  RUN_TEST(test_respects_user_off_after_forcing);
  RUN_TEST(test_keeps_on_after_forcing);
  RUN_TEST(test_default_is_on_when_key_missing);
  RUN_TEST(test_empty_nvs_gets_lang_and_the_humidity_mark_once);
  RUN_TEST(test_a_display_coming_from_the_current_firmware_keeps_its_settings);
  RUN_TEST(test_a_unit_without_the_mark_gets_humidity_enabled_once);
  RUN_TEST(test_a_language_out_of_range_or_of_another_type_gives_the_default);
  RUN_TEST(test_a_store_that_fails_still_gives_usable_settings);
  RUN_TEST(test_store_writes_one_u8_key);
  RUN_TEST(test_store_refuses_a_language_out_of_range);
  RUN_TEST(test_a_running_humidifier_is_always_on_the_screen);
  RUN_TEST(test_disabling_is_refused_while_the_humidity_runs);
  return UNITY_END();
}
