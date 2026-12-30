// Skin probe chain of IncuNest-DC (skin_chain.h): same results as
// applyNTCResult() of the current firmware.
#include <cmath>
#include <unity.h>

#include "skin_chain.h"
#include "skin_probe.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

// Millivolts across the NTC for a resistance, V19 divider (2260 ohm, 2.5 V).
float mvFor(float ohms) { return 2500.0f * ohms / (ohms + 2260.0f); }

constexpr SkinCalibration kNone = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};

} // namespace

void test_fault_classes(void)
{
  TEST_ASSERT_TRUE(skinProbeFault(mvFor(1435.0f)) == SkinProbeReading::Ok);
  TEST_ASSERT_TRUE(skinProbeFault(mvFor(799.0f)) == SkinProbeReading::Short);
  TEST_ASSERT_TRUE(skinProbeFault(mvFor(6001.0f)) == SkinProbeReading::Open);
  TEST_ASSERT_TRUE(skinProbeFault(0.0f) == SkinProbeReading::Short);
  TEST_ASSERT_TRUE(skinProbeFault(2500.0f) == SkinProbeReading::Open);
}

void test_first_reading_is_the_temperature(void)
{
  SkinChain chain;
  const SkinResult r = chain.update(mvFor(1435.0f), false, kNone); // 36 degC in the table
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 36.0f, r.celsius);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 36.0f, r.filtered);
}

void test_a_spike_is_filtered(void)
{
  SkinChain chain;
  chain.update(mvFor(1435.0f), false, kNone); // 36 degC
  const SkinResult r = chain.update(mvFor(1221.0f), false, kNone); // one sample at 40 degC
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_TRUE(r.celsius < 36.1f);
}

void test_faults_give_no_temperature(void)
{
  SkinChain chain;
  SkinResult r = chain.update(mvFor(700.0f), false, kNone);
  TEST_ASSERT_FALSE(r.valid);
  TEST_ASSERT_TRUE(r.reading == SkinProbeReading::Short);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, r.celsius);
  r = chain.update(mvFor(9000.0f), false, kNone);
  TEST_ASSERT_TRUE(r.reading == SkinProbeReading::Open);
  r = chain.update(mvFor(1435.0f), true, kNone); // ADC saturated
  TEST_ASSERT_FALSE(r.valid);
  TEST_ASSERT_TRUE(r.reading == SkinProbeReading::Open);
}

// PRB-114: every resistance between the short and the open thresholds gives a
// temperature. Before, a probe between 42 degC and ~50 degC gave neither a
// temperature nor a fault, and the alarms saw 0 degC: the skin thermal
// cut-out was withdrawn while the probe was hotter than ever.
float firstReading(float ohms)
{
  SkinChain chain; // a new chain: its first reading is not filtered
  const SkinResult r = chain.update(mvFor(ohms), false, kNone);
  TEST_ASSERT_TRUE(r.reading == SkinProbeReading::Ok);
  TEST_ASSERT_TRUE(r.valid);
  return r.celsius;
}

void test_a_hot_or_cold_probe_still_reads(void)
{
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 42.0f, firstReading(1127.0f)); // the old end
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 45.0f, firstReading(998.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 50.7f, firstReading(801.0f)); // just above the short
  TEST_ASSERT_FLOAT_WITHIN(0.05f, 5.0f, firstReading(5839.0f));
  TEST_ASSERT_FLOAT_WITHIN(0.1f, 4.5f, firstReading(5999.0f)); // just below the open
  // Higher means hotter all along the new entries.
  float last = firstReading(6000.0f);
  for (float ohms = 5900.0f; ohms > 800.0f; ohms -= 25.0f) {
    const float t = firstReading(ohms);
    TEST_ASSERT_TRUE(t > last);
    last = t;
  }
}

void test_calibration_and_fine_tune(void)
{
  // Raw 30..40 read as reference 30.5..40.0, then +0.2.
  const SkinCalibration cal = {30.0f, 10.0f, 9.5f, 30.5f, 0.2f};
  SkinChain chain;
  const SkinResult r = chain.update(mvFor(1435.0f), false, cal); // raw 36
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 36.0f, r.filtered);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, (36.0f - 30.0f) * 9.5f / 10.0f + 30.5f + 0.2f, r.celsius);
}

void test_no_calibration_only_fine_tune(void)
{
  const SkinCalibration cal = {30.0f, 0.0f, 9.5f, 30.5f, -0.3f};
  SkinChain chain;
  const SkinResult r = chain.update(mvFor(1435.0f), false, cal);
  TEST_ASSERT_FLOAT_WITHIN(0.01f, 35.7f, r.celsius);
}

void test_negative_is_clamped_to_zero(void)
{
  const SkinCalibration cal = {0.0f, 0.0f, 0.0f, 0.0f, -50.0f};
  SkinChain chain;
  const SkinResult r = chain.update(mvFor(1435.0f), false, cal);
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, r.celsius);
}

// Only the first valid reading since start-up primes the filter: after a
// fault, the filter goes on from where it was.
void test_filter_primed_only_once(void)
{
  SkinChain chain;
  chain.update(mvFor(1435.0f), false, kNone);                 // 36 degC
  chain.update(mvFor(9000.0f), false, kNone);                 // unplugged
  const SkinResult r = chain.update(mvFor(1846.0f), false, kNone); // back, at 30 degC
  TEST_ASSERT_TRUE(r.valid);
  TEST_ASSERT_TRUE(r.celsius > 35.0f);
}

// A calibration that is not a number gives no reading, never a "valid" NaN.
void test_a_calibration_that_is_not_a_number_gives_no_reading(void)
{
  SkinChain chain;
  const SkinCalibration nan_cal = {1000.0f, NAN, 10.0f, 30.0f, 0.0f};
  const SkinResult r = chain.update(mvFor(1435.0f), false, nan_cal);
  TEST_ASSERT_FALSE(r.valid);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_fault_classes);
  RUN_TEST(test_first_reading_is_the_temperature);
  RUN_TEST(test_a_calibration_that_is_not_a_number_gives_no_reading);
  RUN_TEST(test_a_spike_is_filtered);
  RUN_TEST(test_faults_give_no_temperature);
  RUN_TEST(test_a_hot_or_cold_probe_still_reads);
  RUN_TEST(test_calibration_and_fine_tune);
  RUN_TEST(test_no_calibration_only_fine_tune);
  RUN_TEST(test_negative_is_clamped_to_zero);
  RUN_TEST(test_filter_primed_only_once);
  return UNITY_END();
}
