// Time registers of the PCF8563 of the display (disp_rtc.h). Ported from
// Firmware/Display_HMI/test/test_rtc_pcf8563_codec, same cases.
#include <unity.h>

#include "disp_rtc.h"

void setUp(void) {}
void tearDown(void) {}

static const uint8_t kGoodRegs[PCF8563_TIME_REG_COUNT] = {
    0x45,
    0x30,
    0x14,
    0x16,
    0x03,
    0x09,
    0x26,
};
static const uint32_t kGoodEpoch = 1789569045u;

void test_decodes_valid_registers(void) {
  uint32_t epoch = 0;
  TEST_ASSERT_TRUE(pcf8563DecodeTime(kGoodRegs, &epoch));
  TEST_ASSERT_EQUAL_UINT32(kGoodEpoch, epoch);
}

void test_rejects_voltage_low_flag(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT];
  for (int i = 0; i < PCF8563_TIME_REG_COUNT; i++) regs[i] = kGoodRegs[i];
  regs[0] |= 0x80;
  uint32_t epoch = 0xDEADBEEFu;
  TEST_ASSERT_FALSE(pcf8563DecodeTime(regs, &epoch));
  TEST_ASSERT_EQUAL_UINT32(0xDEADBEEFu, epoch);
}

void test_rejects_all_ones(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT];
  for (int i = 0; i < PCF8563_TIME_REG_COUNT; i++) regs[i] = 0xFF;
  uint32_t epoch = 0;
  TEST_ASSERT_FALSE(pcf8563DecodeTime(regs, &epoch));
}

void test_rejects_invalid_bcd_nibble(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT];
  for (int i = 0; i < PCF8563_TIME_REG_COUNT; i++) regs[i] = kGoodRegs[i];
  regs[1] = 0x1A;
  uint32_t epoch = 0;
  TEST_ASSERT_FALSE(pcf8563DecodeTime(regs, &epoch));
}

void test_rejects_impossible_month(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT];
  for (int i = 0; i < PCF8563_TIME_REG_COUNT; i++) regs[i] = kGoodRegs[i];
  regs[5] = 0x13;
  uint32_t epoch = 0;
  TEST_ASSERT_FALSE(pcf8563DecodeTime(regs, &epoch));
}

void test_rejects_nonexistent_date(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT];
  for (int i = 0; i < PCF8563_TIME_REG_COUNT; i++) regs[i] = kGoodRegs[i];
  regs[3] = 0x1F;
  regs[5] = 0x02;
  uint32_t epoch = 0;
  TEST_ASSERT_FALSE(pcf8563DecodeTime(regs, &epoch));
}

void test_rejects_feb_29_in_non_leap_year(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT];
  for (int i = 0; i < PCF8563_TIME_REG_COUNT; i++) regs[i] = kGoodRegs[i];
  regs[3] = 0x29;
  regs[5] = 0x02;
  regs[6] = 0x25;
  uint32_t epoch = 0;
  TEST_ASSERT_FALSE(pcf8563DecodeTime(regs, &epoch));

  regs[6] = 0x24;
  TEST_ASSERT_TRUE(pcf8563DecodeTime(regs, &epoch));
}

void test_rejects_year_2000_default(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT] = {0x00, 0x00, 0x00, 0x01,
                                          0x06, 0x01, 0x00};
  uint32_t epoch = 0;
  TEST_ASSERT_FALSE(pcf8563DecodeTime(regs, &epoch));
}

void test_ignores_unused_high_bits(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT];
  for (int i = 0; i < PCF8563_TIME_REG_COUNT; i++) regs[i] = kGoodRegs[i];
  regs[1] |= 0x80;
  regs[2] |= 0xC0;
  regs[3] |= 0xC0;
  regs[5] |= 0x80;
  uint32_t epoch = 0;
  TEST_ASSERT_TRUE(pcf8563DecodeTime(regs, &epoch));
  TEST_ASSERT_EQUAL_UINT32(kGoodEpoch, epoch);
}

void test_rejects_null_arguments(void) {
  uint32_t epoch = 0;
  TEST_ASSERT_FALSE(pcf8563DecodeTime(nullptr, &epoch));
  TEST_ASSERT_FALSE(pcf8563DecodeTime(kGoodRegs, nullptr));
}

void test_encodes_valid_epoch(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT] = {0};
  TEST_ASSERT_TRUE(pcf8563EncodeTime(kGoodEpoch, regs));
  TEST_ASSERT_EQUAL_HEX8(0x45, regs[0]);
  TEST_ASSERT_EQUAL_HEX8(0x30, regs[1]);
  TEST_ASSERT_EQUAL_HEX8(0x14, regs[2]);
  TEST_ASSERT_EQUAL_HEX8(0x16, regs[3]);
  TEST_ASSERT_EQUAL_HEX8(0x03, regs[4]);
  TEST_ASSERT_EQUAL_HEX8(0x09, regs[5]);
  TEST_ASSERT_EQUAL_HEX8(0x26, regs[6]);
}

void test_encode_clears_voltage_low(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT] = {0};
  TEST_ASSERT_TRUE(pcf8563EncodeTime(kGoodEpoch, regs));
  TEST_ASSERT_EQUAL_HEX8(0x00, regs[0] & 0x80);
}

void test_encode_always_clears_century_bit(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT] = {0};
  TEST_ASSERT_TRUE(pcf8563EncodeTime(1609459200u, regs));
  TEST_ASSERT_EQUAL_HEX8(0x00, regs[5] & 0x80);
  TEST_ASSERT_EQUAL_HEX8(0x21, regs[6]);

  TEST_ASSERT_TRUE(pcf8563EncodeTime(4102444799u, regs));
  TEST_ASSERT_EQUAL_HEX8(0x00, regs[5] & 0x80);
  TEST_ASSERT_EQUAL_HEX8(0x99, regs[6]);
}

void test_encode_rejects_out_of_window(void) {
  uint8_t regs[PCF8563_TIME_REG_COUNT];
  for (int i = 0; i < PCF8563_TIME_REG_COUNT; i++) regs[i] = 0xAA;
  TEST_ASSERT_FALSE(pcf8563EncodeTime(4102444800u, regs));
  TEST_ASSERT_FALSE(pcf8563EncodeTime(0, regs));
  TEST_ASSERT_FALSE(pcf8563EncodeTime(1609459199u, regs));
  for (int i = 0; i < PCF8563_TIME_REG_COUNT; i++) {
    TEST_ASSERT_EQUAL_HEX8(0xAA, regs[i]);
  }
}

static void roundtrip(uint32_t epoch) {
  uint8_t regs[PCF8563_TIME_REG_COUNT] = {0};
  TEST_ASSERT_TRUE(pcf8563EncodeTime(epoch, regs));
  uint32_t back = 0;
  TEST_ASSERT_TRUE(pcf8563DecodeTime(regs, &back));
  TEST_ASSERT_EQUAL_UINT32(epoch, back);
}

void test_roundtrips(void) {
  roundtrip(1609459200u);
  roundtrip(kGoodEpoch);
  roundtrip(1709208000u);
  roundtrip(2147483648u);
  roundtrip(4102444799u);
}

void test_roundtrips_a_full_day(void) {
  const uint32_t base = kGoodEpoch - (kGoodEpoch % 86400u);
  for (unsigned h = 0; h < 24; h++) {
    roundtrip(base + h * 3600u);
    roundtrip(base + h * 3600u + 3599u);
  }
}

int main(int, char **) {
  UNITY_BEGIN();
  RUN_TEST(test_decodes_valid_registers);
  RUN_TEST(test_rejects_voltage_low_flag);
  RUN_TEST(test_rejects_all_ones);
  RUN_TEST(test_rejects_invalid_bcd_nibble);
  RUN_TEST(test_rejects_impossible_month);
  RUN_TEST(test_rejects_nonexistent_date);
  RUN_TEST(test_rejects_feb_29_in_non_leap_year);
  RUN_TEST(test_rejects_year_2000_default);
  RUN_TEST(test_ignores_unused_high_bits);
  RUN_TEST(test_rejects_null_arguments);
  RUN_TEST(test_encodes_valid_epoch);
  RUN_TEST(test_encode_clears_voltage_low);
  RUN_TEST(test_encode_always_clears_century_bit);
  RUN_TEST(test_encode_rejects_out_of_window);
  RUN_TEST(test_roundtrips);
  RUN_TEST(test_roundtrips_a_full_day);
  return UNITY_END();
}
