// Register codes of the BQ25730 configuration (charger_config.h), against the
// values bq_configure_chip() of the current firmware writes on a V19.
#include <unity.h>

#include "charger_adc.h"
#include "charger_config.h"

void setUp(void) {}
void tearDown(void) {}

void test_codes_of_the_v19(void)
{
  TEST_ASSERT_EQUAL_HEX16(0x4F00, chargerIinHostReg(8000));   // 8000/100 - 1 = 79
  TEST_ASSERT_EQUAL_HEX16(0x2480, chargerVindpmReg(12544));   // (12544-3200)/64 = 146
  TEST_ASSERT_EQUAL_HEX16(0x6400, chargerVsysMinReg(11000));  // (11000-1000)/100 = 100
  TEST_ASSERT_EQUAL_HEX16(0x03C0, chargerChargeCurrentReg(1920)); // 15 steps of 128 mA
  TEST_ASSERT_EQUAL_HEX16(0x0100, chargerChargeCurrentReg(512));  // 4 steps: reduced charge
  TEST_ASSERT_EQUAL_HEX16(0x3840, chargerChargeVoltageReg(14400)); // 900 steps of 16 mV
  TEST_ASSERT_EQUAL_HEX16(0x3550, chargerChargeVoltageReg(13648)); // 853 steps: float
}

void test_codes_round_down_and_clamp(void)
{
  TEST_ASSERT_EQUAL_HEX16(0x03C0, chargerChargeCurrentReg(2047)); // still 15 steps
  TEST_ASSERT_EQUAL_HEX16(0x0000, chargerChargeCurrentReg(127));
  TEST_ASSERT_EQUAL_HEX16(0x0000, chargerVindpmReg(3000));  // below the offset: the minimum
  TEST_ASSERT_EQUAL_HEX16(0x0000, chargerVsysMinReg(500));
  TEST_ASSERT_EQUAL_HEX16(0x0000, chargerIinHostReg(50));   // 100 mA is code 0
  TEST_ASSERT_EQUAL_HEX16(0x3FC0, chargerVindpmReg(19520)); // top of the field
}

// ChargeOption0 bit by bit: what the V19 needs and what it must not have.
void test_charge_option0(void)
{
  TEST_ASSERT_EQUAL_HEX16(0x050E, kChargeOption0V19);
  TEST_ASSERT_EQUAL_HEX16(0, kChargeOption0V19 & kChargeOption0LowPower);  // ADC alive on battery
  TEST_ASSERT_EQUAL_HEX16(0, kChargeOption0V19 & kChargeOption0Pwm400kHz); // 800 kHz
  TEST_ASSERT_EQUAL_HEX16(0, kChargeOption0V19 & kChargeOption0Inhibit);   // charging allowed
  TEST_ASSERT_EQUAL_HEX16(0, kChargeOption0V19 & 0x6000);                  // watchdog off
}

void test_the_list_in_order(void)
{
  ChargerRegisterWrite w[kChargerConfigWrites];
  chargerConfigV19(w);
  const uint8_t regs[kChargerConfigWrites]    = {0x00, 0x30, 0x32, 0x34, 0x3A,
                                                 0x0E, 0x0A, 0x0C, 0x02, 0x04};
  const uint16_t values[kChargerConfigWrites] = {0x050E, 0x8C00, 0x0000, 0x0010, 0xA05F,
                                                 0x4F00, 0x2480, 0x6400, 0x03C0, 0x3840};
  for (size_t i = 0; i < kChargerConfigWrites; i++) {
    TEST_ASSERT_EQUAL_HEX8(regs[i], w[i].reg);
    TEST_ASSERT_EQUAL_HEX16(values[i], w[i].value);
    TEST_ASSERT_NOT_NULL(w[i].name);
    // Every bit written is inside what is compared when read back.
    TEST_ASSERT_EQUAL_HEX16(w[i].value, w[i].value & w[i].mask);
  }
  TEST_ASSERT_EQUAL_HEX16(0xA05F, kChargerAdcOption);
}

// Only the PWM frequency makes the configuration fail.
void test_only_the_frequency_is_fatal(void)
{
  ChargerRegisterWrite w[kChargerConfigWrites];
  chargerConfigV19(w);
  TEST_ASSERT_EQUAL_HEX16(kChargeOption0Pwm400kHz, w[0].fatal_mask);
  for (size_t i = 1; i < kChargerConfigWrites; i++) {
    TEST_ASSERT_EQUAL_HEX16(0, w[i].fatal_mask);
  }
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_codes_of_the_v19);
  RUN_TEST(test_codes_round_down_and_clamp);
  RUN_TEST(test_charge_option0);
  RUN_TEST(test_the_list_in_order);
  RUN_TEST(test_only_the_frequency_is_fatal);
  return UNITY_END();
}
