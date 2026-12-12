// Decoding of the BQ25730 registers (charger_adc.h), against the arithmetic
// of charge_status() of the current firmware.
#include <unity.h>

#include "charger_adc.h"

void setUp(void) {}
void tearDown(void) {}

void test_scales_and_offsets(void)
{
  ChargerRegisters r = {};
  r.vbus_psys  = 0xCB00;          // 203 * 96 = 19488 mV
  r.vsys_vbat  = (0xA0 << 8) | 0xA5; // VSYS 160*64+2880 = 13120, VBAT 165*64+2880 = 13440
  r.ibat       = (0x0F << 8) | 0x83; // ICHG 15*128 = 1920; IDCHG low 7 bits 3*512 = 1536
  r.ibus_cmpin = 0x1C00;          // 28 * 100 = 2800 mA
  const ChargerMeasurements m = chargerDecode(r);
  TEST_ASSERT_EQUAL_UINT16(19488, m.vbus_mv);
  TEST_ASSERT_EQUAL_UINT16(13120, m.vsys_mv);
  TEST_ASSERT_EQUAL_UINT16(13440, m.vbat_mv);
  TEST_ASSERT_EQUAL_UINT16(1920, m.ichg_ma);
  TEST_ASSERT_EQUAL_UINT16(1536, m.idchg_ma);
  TEST_ASSERT_EQUAL_UINT16(2800, m.iin_ma);
}

void test_states(void)
{
  ChargerRegisters r = {};
  r.status = 0;
  TEST_ASSERT_TRUE(chargerDecode(r).state == ChargerState::NoPower);
  r.status = 0x8000;
  TEST_ASSERT_TRUE(chargerDecode(r).state == ChargerState::Float);
  r.status = 0x8400;
  TEST_ASSERT_TRUE(chargerDecode(r).state == ChargerState::Absorption);
  r.status = 0x8200;
  TEST_ASSERT_TRUE(chargerDecode(r).state == ChargerState::Absorption);
  for (int bit = 2; bit <= 7; bit++) {
    r.status = static_cast<uint16_t>(0x8400 | (1u << bit));
    const ChargerMeasurements m = chargerDecode(r);
    TEST_ASSERT_TRUE(m.fault);
    TEST_ASSERT_TRUE(m.state == ChargerState::Fault);
  }
  // Bits that are not faults (ICO done, VINDPM, IINDPM, OTG, 1, 0).
  r.status = 0x8000 | (1u << 14) | (1u << 12) | (1u << 11) | (1u << 8) | 0x3;
  TEST_ASSERT_TRUE(chargerDecode(r).state == ChargerState::Float);
}

void test_zero_registers(void)
{
  const ChargerMeasurements m = chargerDecode(ChargerRegisters{});
  TEST_ASSERT_EQUAL_UINT16(2880, m.vbat_mv); // the offset alone
  TEST_ASSERT_EQUAL_UINT16(0, m.vbus_mv);
  TEST_ASSERT_EQUAL_UINT16(0, m.idchg_ma);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_scales_and_offsets);
  RUN_TEST(test_states);
  RUN_TEST(test_zero_registers);
  return UNITY_END();
}
