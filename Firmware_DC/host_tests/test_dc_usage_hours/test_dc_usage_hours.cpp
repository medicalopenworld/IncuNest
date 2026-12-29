// Hours of use of the device and of each actuator (UsageHours).
#include <unity.h>

#include "fake_kv_store.h"
#include "kv_float.h"
#include "settings_keys.h"
#include "usage_hours.h"

using namespace settings_keys;

void setUp(void) {}
void tearDown(void) {}

namespace {

constexpr uint32_t kHourMs = 3600u * 1000u;

constexpr UsageInputs kNothing   = {false, false, false, false};
constexpr UsageInputs kTemp      = {true, false, false, false};
constexpr UsageInputs kHum       = {false, true, false, false};
constexpr UsageInputs kTempHum   = {true, true, false, false};
constexpr UsageInputs kPhotoLit  = {false, false, true, true};
constexpr UsageInputs kPhotoDark = {false, false, true, false};

float stored(FakeKvStore &kv, const char *key)
{
  return kvGetFloatOr(kv, NS_RT, key, -1.0f);
}

} // namespace

void test_with_nothing_on_only_standby_counts(void)
{
  UsageHours u;
  u.count(kNothing, 1000);
  TEST_ASSERT_EQUAL_UINT32(1000, u.pendingMs(USAGE_STANDBY));
  for (uint8_t c = USAGE_CONTROL; c < USAGE_COUNT; c++) {
    TEST_ASSERT_EQUAL_UINT32(0, u.pendingMs(static_cast<UsageCounter>(c)));
  }
}

void test_temperature_counts_control_heater_and_fan(void)
{
  UsageHours u;
  u.count(kTemp, 2000);
  TEST_ASSERT_EQUAL_UINT32(0, u.pendingMs(USAGE_STANDBY));
  TEST_ASSERT_EQUAL_UINT32(2000, u.pendingMs(USAGE_CONTROL));
  TEST_ASSERT_EQUAL_UINT32(2000, u.pendingMs(USAGE_HEATER));
  TEST_ASSERT_EQUAL_UINT32(2000, u.pendingMs(USAGE_FAN));
  TEST_ASSERT_EQUAL_UINT32(0, u.pendingMs(USAGE_HUMIDIFIER));
}

// The fan runs for the humidity alone, but counts once with both on.
void test_humidity_counts_the_fan_only_without_temperature(void)
{
  UsageHours u;
  u.count(kHum, 1000);
  TEST_ASSERT_EQUAL_UINT32(1000, u.pendingMs(USAGE_HUMIDIFIER));
  TEST_ASSERT_EQUAL_UINT32(1000, u.pendingMs(USAGE_FAN));
  TEST_ASSERT_EQUAL_UINT32(0, u.pendingMs(USAGE_HEATER));
  u.count(kTempHum, 1000);
  TEST_ASSERT_EQUAL_UINT32(2000, u.pendingMs(USAGE_HUMIDIFIER));
  TEST_ASSERT_EQUAL_UINT32(2000, u.pendingMs(USAGE_FAN));
  TEST_ASSERT_EQUAL_UINT32(2000, u.pendingMs(USAGE_CONTROL));
}

// Phototherapy ordered is control time; the lamp hours need real exposure.
void test_phototherapy_counts_the_lamp_only_when_lit(void)
{
  UsageHours u;
  u.count(kPhotoDark, 1000);
  TEST_ASSERT_EQUAL_UINT32(1000, u.pendingMs(USAGE_CONTROL));
  TEST_ASSERT_EQUAL_UINT32(0, u.pendingMs(USAGE_PHOTO));
  TEST_ASSERT_EQUAL_UINT32(0, u.pendingMs(USAGE_STANDBY));
  u.count(kPhotoLit, 1000);
  TEST_ASSERT_EQUAL_UINT32(1000, u.pendingMs(USAGE_PHOTO));
}

// Finding PRB-50: the fan runs with the phototherapy alone, lamp lit or not,
// and its hours count; once, whatever else is on.
void test_the_fan_counts_with_the_phototherapy_alone(void)
{
  UsageHours u;
  u.count(kPhotoDark, 1000);
  TEST_ASSERT_EQUAL_UINT32(1000, u.pendingMs(USAGE_FAN));
  u.count(kPhotoLit, 1000);
  TEST_ASSERT_EQUAL_UINT32(2000, u.pendingMs(USAGE_FAN));
  TEST_ASSERT_EQUAL_UINT32(0, u.pendingMs(USAGE_HEATER));
  const UsageInputs all = {true, true, true, true};
  u.count(all, 1000);
  TEST_ASSERT_EQUAL_UINT32(3000, u.pendingMs(USAGE_FAN));
  u.count(kNothing, 1000);
  TEST_ASSERT_EQUAL_UINT32(3000, u.pendingMs(USAGE_FAN));
}

// The current firmware lost a therapy shorter than 15 min; DC keeps it.
void test_short_therapies_add_up(void)
{
  UsageHours u;
  for (int i = 0; i < 6; i++) {
    u.count(kTemp, 10u * 60u * 1000u);
    u.count(kNothing, 60u * 1000u);
  }
  TEST_ASSERT_EQUAL_UINT32(kHourMs, u.pendingMs(USAGE_HEATER));
  TEST_ASSERT_EQUAL_UINT32(6u * 60u * 1000u, u.pendingMs(USAGE_STANDBY));
}

void test_save_adds_to_the_counters_and_writes_them(void)
{
  FakeKvStore kv;
  DeviceSettings s     = {};
  s.heaterActiveTime   = 10.0f;
  s.fanActiveTime      = 20.0f;
  s.controlActiveTime  = 30.0f;
  UsageHours u;
  u.count(kTemp, kHourMs / 4);
  TEST_ASSERT_TRUE(u.save(kv, s));
  TEST_ASSERT_EQUAL_FLOAT(10.25f, s.heaterActiveTime);
  TEST_ASSERT_EQUAL_FLOAT(20.25f, s.fanActiveTime);
  TEST_ASSERT_EQUAL_FLOAT(30.25f, s.controlActiveTime);
  TEST_ASSERT_EQUAL_FLOAT(10.25f, stored(kv, KEY_RT_HEATER));
  TEST_ASSERT_EQUAL_FLOAT(20.25f, stored(kv, KEY_RT_FAN));
  TEST_ASSERT_EQUAL_FLOAT(30.25f, stored(kv, KEY_RT_CTRL));
  TEST_ASSERT_EQUAL_UINT32(0, u.pendingMs(USAGE_HEATER));
}

// Wear: a counter that did not grow is not written.
void test_save_writes_only_the_counters_that_grew(void)
{
  FakeKvStore kv;
  DeviceSettings s = {};
  UsageHours u;
  u.count(kNothing, 1000);
  TEST_ASSERT_TRUE(u.save(kv, s));
  TEST_ASSERT_EQUAL(1, kv.writes);
  TEST_ASSERT_EQUAL_FLOAT(-1.0f, stored(kv, KEY_RT_HEATER));
  TEST_ASSERT_TRUE(u.save(kv, s));
  TEST_ASSERT_EQUAL(1, kv.writes);
}

void test_a_failed_write_keeps_the_time_for_the_next_try(void)
{
  FakeKvStore kv;
  DeviceSettings s   = {};
  s.heaterActiveTime = 5.0f;
  UsageHours u;
  u.count(kTemp, kHourMs);
  kv.fail_writes = true;
  TEST_ASSERT_FALSE(u.save(kv, s));
  TEST_ASSERT_EQUAL_FLOAT(5.0f, s.heaterActiveTime);
  TEST_ASSERT_EQUAL_UINT32(kHourMs, u.pendingMs(USAGE_HEATER));
  TEST_ASSERT_EQUAL_FLOAT(6.0f, u.hours(s, USAGE_HEATER));
  kv.fail_writes = false;
  TEST_ASSERT_TRUE(u.save(kv, s));
  TEST_ASSERT_EQUAL_FLOAT(6.0f, s.heaterActiveTime);
}

// A float near 10 000 h steps by about 4 s: 15 min still adds right.
void test_a_quarter_of_an_hour_is_not_lost_on_a_large_counter(void)
{
  FakeKvStore kv;
  DeviceSettings s   = {};
  s.heaterActiveTime = 9999.0f;
  UsageHours u;
  for (int i = 0; i < 4; i++) {
    u.count(kTemp, UsageHours::kSavePeriodMs);
    TEST_ASSERT_TRUE(u.save(kv, s));
  }
  TEST_ASSERT_FLOAT_WITHIN(0.002f, 10000.0f, s.heaterActiveTime);
}

void test_the_count_saturates_instead_of_wrapping(void)
{
  UsageHours u;
  u.count(kNothing, UINT32_MAX - 10);
  u.count(kNothing, 100);
  TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, u.pendingMs(USAGE_STANDBY));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_with_nothing_on_only_standby_counts);
  RUN_TEST(test_temperature_counts_control_heater_and_fan);
  RUN_TEST(test_humidity_counts_the_fan_only_without_temperature);
  RUN_TEST(test_the_fan_counts_with_the_phototherapy_alone);
  RUN_TEST(test_phototherapy_counts_the_lamp_only_when_lit);
  RUN_TEST(test_short_therapies_add_up);
  RUN_TEST(test_save_adds_to_the_counters_and_writes_them);
  RUN_TEST(test_save_writes_only_the_counters_that_grew);
  RUN_TEST(test_a_failed_write_keeps_the_time_for_the_next_try);
  RUN_TEST(test_a_quarter_of_an_hour_is_not_lost_on_a_large_counter);
  RUN_TEST(test_the_count_saturates_instead_of_wrapping);
  return UNITY_END();
}
