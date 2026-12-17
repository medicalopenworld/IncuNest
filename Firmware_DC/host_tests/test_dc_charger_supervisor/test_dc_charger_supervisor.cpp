// Supervisor of the charger (charger_supervisor.h): configuration and its
// retries, the return of the mains, the charge policy and the step from
// absorption to float.
#include <unity.h>

#include <vector>

#include "charger_config.h"
#include "charger_supervisor.h"

namespace {

// A charger that writes down what it is asked and fails when told to.
class FakePort : public ChargerPort {
 public:
  bool configure() override
  {
    configures++;
    return !fail_configure;
  }
  bool setChargeInhibit(bool inhibit) override
  {
    inhibits.push_back(inhibit);
    return !fail_writes;
  }
  bool setChargeCurrent(uint16_t ma) override
  {
    currents.push_back(ma);
    return !fail_writes;
  }
  bool setChargeVoltage(uint16_t mv) override
  {
    voltages.push_back(mv);
    return !fail_writes;
  }
  int writes() const
  {
    return static_cast<int>(inhibits.size() + currents.size() + voltages.size());
  }

  bool fail_configure = false;
  bool fail_writes    = false;
  int configures      = 0;
  std::vector<bool> inhibits;
  std::vector<uint16_t> currents;
  std::vector<uint16_t> voltages;
};

FakePort port;
ChargerSupervisor sup;

ChargerMeasurements reading(bool adapter, uint16_t vbat_mv, uint16_t ichg_ma)
{
  ChargerMeasurements m = {};
  m.ac_present = adapter;
  m.vbat_mv    = vbat_mv;
  m.ichg_ma    = ichg_ma;
  return m;
}

// One reading a second from `from_s` to `to_s` inclusive. Returns the events
// of all of them together.
uint16_t readings(uint32_t from_s, uint32_t to_s, bool adapter, uint16_t vbat_mv, uint16_t ichg_ma)
{
  uint16_t events = 0;
  for (uint32_t s = from_s; s <= to_s; s++) {
    events |= sup.onReading(port, true, reading(adapter, vbat_mv, ichg_ma), s * 1000u);
  }
  return events;
}

} // namespace

void setUp(void)
{
  port = FakePort();
  sup.reset();
}
void tearDown(void) {}

void test_configured_at_start_up(void)
{
  TEST_ASSERT_EQUAL_HEX16(kChargerConfigured, sup.begin(port, 100));
  TEST_ASSERT_TRUE(sup.configured());
  TEST_ASSERT_EQUAL(1, port.configures);
  // Nothing more to do while it stays configured.
  TEST_ASSERT_EQUAL_HEX16(0, sup.poll(port, 200));
  TEST_ASSERT_EQUAL_HEX16(0, sup.poll(port, 600000));
  TEST_ASSERT_EQUAL(1, port.configures);
}

// 5 s, then the wait doubles up to 5 min; the failure is said once every 5 min.
void test_retries_with_a_growing_wait(void)
{
  port.fail_configure = true;
  TEST_ASSERT_EQUAL_HEX16(kChargerConfigFailed, sup.begin(port, 0));
  TEST_ASSERT_FALSE(sup.configured());
  TEST_ASSERT_EQUAL_HEX16(0, sup.poll(port, 4999));
  TEST_ASSERT_EQUAL(1, port.configures);
  TEST_ASSERT_EQUAL_HEX16(0, sup.poll(port, 5000)); // tried, failed, not said again
  TEST_ASSERT_EQUAL(2, port.configures);
  TEST_ASSERT_EQUAL_HEX16(0, sup.poll(port, 14999));
  TEST_ASSERT_EQUAL(2, port.configures);
  sup.poll(port, 15000);
  TEST_ASSERT_EQUAL(3, port.configures);

  // Passes every 200 ms for 40 minutes: 5, 10, 20, 40, 80, 160 and then 300 s.
  uint32_t said = 0;
  for (uint32_t t = 15200; t <= 40u * 60u * 1000u; t += 200) {
    if (sup.poll(port, t) & kChargerConfigFailed) {
      said++;
    }
  }
  // Attempts at 0, 5, 15, 35, 75, 155, 315 s and then every 300 s up to 2400 s.
  TEST_ASSERT_EQUAL(7 + 6, port.configures);
  TEST_ASSERT_EQUAL_UINT32(300000, sup.status().retry_wait_ms);
  TEST_ASSERT_TRUE(said >= 6 && said <= 8); // about one every 5 min
  TEST_ASSERT_EQUAL_UINT32(13, sup.status().config_failures);

  port.fail_configure = false;
  uint16_t events     = 0;
  for (uint32_t t = 40u * 60u * 1000u; t <= 46u * 60u * 1000u; t += 200) {
    events |= sup.poll(port, t);
  }
  TEST_ASSERT_EQUAL_HEX16(kChargerConfigured, events);
  TEST_ASSERT_TRUE(sup.configured());
  TEST_ASSERT_EQUAL_UINT32(0, sup.status().retry_wait_ms);
}

// On battery nothing is written, whatever the battery voltage.
void test_without_the_adapter_nothing_is_written(void)
{
  sup.begin(port, 0);
  TEST_ASSERT_EQUAL_HEX16(0, readings(1, 200, false, 12500, 0));
  TEST_ASSERT_EQUAL_HEX16(0, readings(201, 210, false, 9800, 0));
  TEST_ASSERT_EQUAL(1, port.configures);
  TEST_ASSERT_EQUAL(0, port.writes());
  TEST_ASSERT_FALSE(sup.inFloat());
  // The policy was followed all the same.
  TEST_ASSERT_EQUAL(CHG_POLICY_REDUCED, sup.status().policy_wanted);
  TEST_ASSERT_EQUAL(CHG_POLICY_NORMAL, sup.status().policy_applied);
}

void test_the_mains_come_back(void)
{
  sup.begin(port, 0);
  readings(1, 5, false, 12500, 0);
  TEST_ASSERT_EQUAL_HEX16(kChargerMainsBack, readings(6, 6, true, 12500, 1900));
  TEST_ASSERT_EQUAL(2, port.configures);
  TEST_ASSERT_TRUE(sup.status().adapter_seen);
  // No more configurations while it stays.
  TEST_ASSERT_EQUAL_HEX16(0, readings(7, 30, true, 12600, 1900));
  TEST_ASSERT_EQUAL(2, port.configures);
  // A reading that fails is not a cut.
  sup.onReading(port, false, ChargerMeasurements{}, 31000);
  readings(32, 33, true, 12600, 1900);
  TEST_ASSERT_EQUAL(2, port.configures);
  // A real cut and return: once more.
  readings(34, 35, false, 12600, 0);
  readings(36, 37, true, 12600, 1900);
  TEST_ASSERT_EQUAL(3, port.configures);
}

void test_the_mains_come_back_and_the_configuration_fails(void)
{
  sup.begin(port, 0);
  readings(1, 2, false, 12500, 0);
  port.fail_configure = true;
  TEST_ASSERT_EQUAL_HEX16(kChargerMainsBackFailed, readings(3, 3, true, 12500, 1900));
  TEST_ASSERT_TRUE(sup.reconfigFailing());
  TEST_ASSERT_TRUE(sup.configured()); // the one of the start-up still stands
  // Tried again at every reading, said only once.
  TEST_ASSERT_EQUAL_HEX16(0, readings(4, 10, true, 12500, 1900));
  TEST_ASSERT_EQUAL(1 + 8, port.configures);
  port.fail_configure = false;
  TEST_ASSERT_EQUAL_HEX16(kChargerMainsBack, readings(11, 11, true, 12500, 1900));
  TEST_ASSERT_FALSE(sup.reconfigFailing());
  readings(12, 20, true, 12500, 1900);
  TEST_ASSERT_EQUAL(1 + 8 + 1, port.configures);
}

// The adapter goes away while the configuration was failing: closed.
void test_a_failing_reconfiguration_ends_with_the_cut(void)
{
  sup.begin(port, 0);
  port.fail_configure = true;
  readings(1, 3, true, 12500, 1900);
  TEST_ASSERT_TRUE(sup.reconfigFailing());
  readings(4, 4, false, 12500, 0);
  TEST_ASSERT_FALSE(sup.reconfigFailing());
  const int before = port.configures;
  readings(5, 9, false, 12500, 0);
  TEST_ASSERT_EQUAL(before, port.configures);
}

void test_charge_policy(void)
{
  sup.begin(port, 0);
  readings(1, 3, true, 12500, 1900);
  TEST_ASSERT_EQUAL(0, port.writes());

  // Above 15.0 V: inhibited, written once.
  TEST_ASSERT_EQUAL_HEX16(kChargerPolicyApplied, readings(4, 4, true, 15100, 1900));
  readings(5, 8, true, 15100, 1900);
  TEST_ASSERT_EQUAL(1, static_cast<int>(port.inhibits.size()));
  TEST_ASSERT_TRUE(port.inhibits[0]);
  TEST_ASSERT_EQUAL(0, static_cast<int>(port.currents.size()));
  // Still inhibited at 14.8 V (it releases below 14.7 V).
  readings(9, 10, true, 14800, 1900);
  TEST_ASSERT_EQUAL(1, static_cast<int>(port.inhibits.size()));
  // Released: charge allowed again at the normal current.
  TEST_ASSERT_EQUAL_HEX16(kChargerPolicyApplied, readings(11, 11, true, 14600, 1900));
  TEST_ASSERT_FALSE(port.inhibits[1]);
  TEST_ASSERT_EQUAL_UINT16(1920, port.currents[0]);
  // A deeply discharged battery: 512 mA until it is above 11.0 V.
  TEST_ASSERT_EQUAL_HEX16(kChargerPolicyApplied, readings(12, 12, true, 10400, 1900));
  TEST_ASSERT_EQUAL_UINT16(512, port.currents[1]);
  readings(13, 14, true, 10900, 500);
  TEST_ASSERT_EQUAL(2, static_cast<int>(port.currents.size()));
  TEST_ASSERT_EQUAL_HEX16(kChargerPolicyApplied, readings(15, 15, true, 11100, 500));
  TEST_ASSERT_EQUAL_UINT16(1920, port.currents[2]);
  TEST_ASSERT_EQUAL(CHG_POLICY_NORMAL, sup.status().policy_applied);
}

void test_policy_write_that_fails_is_tried_again(void)
{
  sup.begin(port, 0);
  readings(1, 2, true, 12500, 1900);
  port.fail_writes = true;
  TEST_ASSERT_EQUAL_HEX16(kChargerPolicyFailed, readings(3, 3, true, 10400, 1900));
  TEST_ASSERT_EQUAL_HEX16(0, readings(4, 6, true, 10400, 1900)); // said once
  TEST_ASSERT_EQUAL(CHG_POLICY_NORMAL, sup.status().policy_applied);
  TEST_ASSERT_EQUAL(4, static_cast<int>(port.inhibits.size())); // one attempt a reading
  port.fail_writes = false;
  TEST_ASSERT_EQUAL_HEX16(kChargerPolicyApplied, readings(7, 7, true, 10400, 1900));
  TEST_ASSERT_EQUAL(CHG_POLICY_REDUCED, sup.status().policy_applied);
}

// The mode reached on battery is applied when the adapter comes back, after
// the configuration, which leaves the normal current.
void test_policy_of_a_discharged_battery_when_the_mains_come_back(void)
{
  sup.begin(port, 0);
  readings(1, 5, false, 10200, 0);
  const uint16_t events = readings(6, 6, true, 10200, 0);
  TEST_ASSERT_EQUAL_HEX16(kChargerMainsBack | kChargerPolicyApplied, events);
  TEST_ASSERT_EQUAL_UINT16(512, port.currents[0]);
  TEST_ASSERT_EQUAL(CHG_POLICY_REDUCED, sup.status().policy_applied);
}

void test_absorption_to_float(void)
{
  sup.begin(port, 0);
  readings(1, 100, true, 13800, 1900);
  TEST_ASSERT_EQUAL(0, static_cast<int>(port.voltages.size()));
  // Below 320 mA from second 101: float 60 s later.
  TEST_ASSERT_EQUAL_HEX16(0, readings(101, 160, true, 14400, 256));
  TEST_ASSERT_FALSE(sup.inFloat());
  TEST_ASSERT_EQUAL_HEX16(kChargerFloatEntered, readings(161, 161, true, 14400, 256));
  TEST_ASSERT_TRUE(sup.inFloat());
  TEST_ASSERT_EQUAL(1, static_cast<int>(port.voltages.size()));
  TEST_ASSERT_EQUAL_UINT16(13648, port.voltages[0]);
  // It stays in float, and nothing is written again, whatever the current.
  readings(162, 400, true, 13600, 0);
  readings(401, 410, true, 13600, 1900);
  TEST_ASSERT_TRUE(sup.inFloat());
  TEST_ASSERT_EQUAL(1, static_cast<int>(port.voltages.size()));
}

void test_the_60_s_must_be_in_a_row(void)
{
  sup.begin(port, 0);
  readings(1, 1, true, 14400, 1900);
  readings(2, 50, true, 14400, 256);
  readings(51, 51, true, 14400, 384); // one reading above: it starts again
  readings(52, 111, true, 14400, 256);
  TEST_ASSERT_FALSE(sup.inFloat());
  readings(112, 112, true, 14400, 256);
  TEST_ASSERT_TRUE(sup.inFloat());
}

// The current firmware marks float without looking at the result of the
// write. Here it is float only once the float voltage is really written.
void test_float_write_that_fails_is_tried_again(void)
{
  sup.begin(port, 0);
  readings(1, 1, true, 14400, 1900);
  port.fail_writes = true;
  const uint16_t events = readings(2, 70, true, 14400, 256);
  TEST_ASSERT_EQUAL_HEX16(kChargerFloatFailed, events); // said once
  TEST_ASSERT_FALSE(sup.inFloat());
  TEST_ASSERT_TRUE(port.voltages.size() > 1); // tried at every reading since second 62
  port.fail_writes = false;
  TEST_ASSERT_EQUAL_HEX16(kChargerFloatEntered, readings(71, 71, true, 14400, 256));
  TEST_ASSERT_TRUE(sup.inFloat());
}

// A cut and return of the mains goes back to absorption.
void test_the_mains_coming_back_restart_absorption(void)
{
  sup.begin(port, 0);
  readings(1, 70, true, 14400, 256);
  TEST_ASSERT_TRUE(sup.inFloat());
  readings(71, 72, false, 12900, 0);
  TEST_ASSERT_TRUE(sup.inFloat()); // nothing written yet: the chip still holds the float voltage
  readings(73, 73, true, 12900, 1900);
  TEST_ASSERT_FALSE(sup.inFloat());
  readings(74, 200, true, 14400, 1900);
  TEST_ASSERT_FALSE(sup.inFloat());
}

// A charger that could not be configured gets no other write.
void test_nothing_is_written_to_a_charger_not_configured(void)
{
  port.fail_configure = true;
  sup.begin(port, 0);
  readings(1, 100, true, 15200, 0);
  TEST_ASSERT_EQUAL(0, port.writes());
  TEST_ASSERT_FALSE(sup.inFloat());
  TEST_ASSERT_EQUAL(CHG_POLICY_NORMAL, sup.status().policy_applied);
  TEST_ASSERT_EQUAL(CHG_POLICY_INHIBIT, sup.status().policy_wanted);
}

// Readings that fail change nothing and do not count as time below the
// threshold being broken.
void test_invalid_readings(void)
{
  sup.begin(port, 0);
  readings(1, 30, true, 14400, 256);
  for (uint32_t s = 31; s <= 40; s++) {
    TEST_ASSERT_EQUAL_HEX16(0, sup.onReading(port, false, ChargerMeasurements{}, s * 1000u));
  }
  TEST_ASSERT_EQUAL(0, port.writes());
  readings(41, 62, true, 14400, 256);
  TEST_ASSERT_TRUE(sup.inFloat());
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_configured_at_start_up);
  RUN_TEST(test_retries_with_a_growing_wait);
  RUN_TEST(test_without_the_adapter_nothing_is_written);
  RUN_TEST(test_the_mains_come_back);
  RUN_TEST(test_the_mains_come_back_and_the_configuration_fails);
  RUN_TEST(test_a_failing_reconfiguration_ends_with_the_cut);
  RUN_TEST(test_charge_policy);
  RUN_TEST(test_policy_write_that_fails_is_tried_again);
  RUN_TEST(test_policy_of_a_discharged_battery_when_the_mains_come_back);
  RUN_TEST(test_absorption_to_float);
  RUN_TEST(test_the_60_s_must_be_in_a_row);
  RUN_TEST(test_float_write_that_fails_is_tried_again);
  RUN_TEST(test_the_mains_coming_back_restart_absorption);
  RUN_TEST(test_nothing_is_written_to_a_charger_not_configured);
  RUN_TEST(test_invalid_readings);
  return UNITY_END();
}
