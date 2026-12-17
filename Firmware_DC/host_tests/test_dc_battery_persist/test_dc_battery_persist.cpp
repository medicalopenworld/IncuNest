// When the percentage of the battery gauge is stored (battery_persist.h).
#include <unity.h>

#include "battery_persist.h"

void setUp(void) {}
void tearDown(void) {}

namespace {
BatteryGauge gauge(BattGaugeState state, uint8_t percent, bool known)
{
  BatteryGauge g = BATTERY_GAUGE_INITIALIZER;
  g.state        = state;
  g.percent      = percent;
  g.known        = known;
  return g;
}
} // namespace

void test_nothing_known_nothing_stored(void)
{
  TEST_ASSERT_FALSE(batteryPersistDue(-1, gauge(BATT_GAUGE_UNKNOWN, 0, false)));
  TEST_ASSERT_FALSE(batteryPersistDue(-1, gauge(BATT_GAUGE_DISCHARGING, 80, false)));
  TEST_ASSERT_FALSE(batteryPersistDue(50, gauge(BATT_GAUGE_UNKNOWN, 80, true)));
}

void test_the_first_known_value_is_stored(void)
{
  TEST_ASSERT_TRUE(batteryPersistDue(-1, gauge(BATT_GAUGE_DISCHARGING, 80, true)));
  TEST_ASSERT_TRUE(batteryPersistDue(-1, gauge(BATT_GAUGE_CHARGING, 0, true)));
}

void test_every_five_points(void)
{
  TEST_ASSERT_FALSE(batteryPersistDue(80, gauge(BATT_GAUGE_DISCHARGING, 80, true)));
  TEST_ASSERT_FALSE(batteryPersistDue(80, gauge(BATT_GAUGE_DISCHARGING, 76, true)));
  TEST_ASSERT_TRUE(batteryPersistDue(80, gauge(BATT_GAUGE_DISCHARGING, 75, true)));
  TEST_ASSERT_FALSE(batteryPersistDue(80, gauge(BATT_GAUGE_CHARGING, 84, true)));
  TEST_ASSERT_TRUE(batteryPersistDue(80, gauge(BATT_GAUGE_CHARGING, 85, true)));
}

void test_full_is_stored_at_once(void)
{
  TEST_ASSERT_TRUE(batteryPersistDue(99, gauge(BATT_GAUGE_FULL, 100, true)));
  TEST_ASSERT_FALSE(batteryPersistDue(100, gauge(BATT_GAUGE_FULL, 100, true)));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_nothing_known_nothing_stored);
  RUN_TEST(test_the_first_known_value_is_stored);
  RUN_TEST(test_every_five_points);
  RUN_TEST(test_full_is_stored_at_once);
  return UNITY_END();
}
