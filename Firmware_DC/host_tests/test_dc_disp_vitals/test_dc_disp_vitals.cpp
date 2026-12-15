// The pulse oximeter lines on the display (stage D3, disp_vitals of
// incunest_dc_display_logic). Ported from the current display:
// Firmware/Display_HMI/test/test_vit_msg, test_ppg_fifo and test_spo2_probe.
#include <cmath>
#include <cstdio>
#include <unity.h>

#include "disp_vitals.h"
#include "spo2_link.h"

void setUp(void) {}
void tearDown(void) {}

// --- CTRL,VIT ------------------------------------------------------------------

void test_vit_three_fields(void)
{
  DispVit m = {};
  TEST_ASSERT_TRUE(dispParseVit("CTRL,VIT,162,98,0.72", &m));
  TEST_ASSERT_EQUAL_UINT16(162, m.hr);
  TEST_ASSERT_EQUAL_UINT8(98, m.spo2);
  TEST_ASSERT_FLOAT_WITHIN(1e-5f, 0.72f, m.pi);
}

void test_vit_hr_above_255_keeps_every_bit(void)
{
  DispVit m = {};
  TEST_ASSERT_TRUE(dispParseVit("CTRL,VIT,258,97,1.50", &m));
  TEST_ASSERT_EQUAL_UINT16(258, m.hr);
}

void test_vit_no_values_as_the_board_sends_them(void)
{
  DispVit m = {};
  TEST_ASSERT_TRUE(dispParseVit("CTRL,VIT,0,0,nan", &m));
  TEST_ASSERT_EQUAL_UINT16(0, m.hr);
  TEST_ASSERT_EQUAL_UINT8(0, m.spo2);
  TEST_ASSERT_TRUE(std::isnan(m.pi));
  TEST_ASSERT_TRUE(dispParseVit("CTRL,VIT,0,0,0.00", &m));
  TEST_ASSERT_EQUAL_FLOAT(0.0f, m.pi);
}

void test_vit_two_fields_and_trailing_fields(void)
{
  DispVit m = {};
  TEST_ASSERT_TRUE(dispParseVit("CTRL,VIT,140,97", &m));
  TEST_ASSERT_EQUAL_UINT16(140, m.hr);
  TEST_ASSERT_EQUAL_FLOAT(0.0f, m.pi);
  TEST_ASSERT_TRUE(dispParseVit("CTRL,VIT,140,97,1.20,9", &m));
  TEST_ASSERT_FLOAT_WITHIN(1e-5f, 1.20f, m.pi);
  TEST_ASSERT_TRUE(dispParseVit("CTRL,VIT,140,97,1.20\r\n", &m));
}

void test_vit_rejects_malformed_and_out_of_range(void)
{
  const char *bad[] = {
      "CTRL,VIT,",       "CTRL,VIT,140",       "CTRL,VIT,a,97",     "CTRL,VIT,140,b",
      "CTRL,VI,140,97",  "CTRL,VIT,-1,97",     "CTRL,VIT,301,97",   "CTRL,VIT,140,101",
      "CTRL,VIT,140,97x", "CTRL,VIT,140,97,zz", "CTRL,VIT,140,97,-1", "CTRL,VIT,140,97,1.2y",
  };
  DispVit m = {777, 77, 7.5f};
  for (const char *line : bad) {
    TEST_ASSERT_FALSE_MESSAGE(dispParseVit(line, &m), line);
  }
  // Untouched by every failure.
  TEST_ASSERT_EQUAL_UINT16(777, m.hr);
  TEST_ASSERT_EQUAL_UINT8(77, m.spo2);
  TEST_ASSERT_EQUAL_FLOAT(7.5f, m.pi);
}

// --- CTRL,PROBE ------------------------------------------------------------------

void test_probe_values_mirror_the_board(void)
{
  TEST_ASSERT_EQUAL_UINT8(kSpo2ProbeDisconnected, kDispProbeDisconnected);
  TEST_ASSERT_EQUAL_UINT8(kSpo2ProbeApplied, kDispProbeApplied);
}

void test_probe_parse(void)
{
  uint8_t s = 99;
  for (int v = 0; v <= 4; v++) {
    char line[24];
    snprintf(line, sizeof(line), "CTRL,PROBE,%d", v);
    TEST_ASSERT_TRUE(dispParseProbe(line, &s));
    TEST_ASSERT_EQUAL_UINT8(v, s);
  }
  TEST_ASSERT_TRUE(dispParseProbe("CTRL,PROBE,7", &s)); // kept as it came
  TEST_ASSERT_EQUAL_UINT8(7, s);
  s = 99;
  TEST_ASSERT_FALSE(dispParseProbe("CTRL,PROBE,", &s));
  TEST_ASSERT_FALSE(dispParseProbe("CTRL,PROBE,-1", &s));
  TEST_ASSERT_FALSE(dispParseProbe("CTRL,PROBE,256", &s));
  TEST_ASSERT_FALSE(dispParseProbe("CTRL,PROBE,2,1", &s));
  TEST_ASSERT_EQUAL_UINT8(99, s);
}

void test_only_state_2_is_on_the_baby(void)
{
  for (int v = 0; v <= 255; v++) {
    const bool applied = dispProbeApplied(true, static_cast<uint8_t>(v));
    TEST_ASSERT_EQUAL(v == 2, applied);
  }
  // No state yet: no contact, even if the stored byte says 2.
  TEST_ASSERT_FALSE(dispProbeApplied(false, kDispProbeApplied));
}

// --- CTRL,PPG --------------------------------------------------------------------

void test_ppg_parse(void)
{
  uint8_t v = 9;
  TEST_ASSERT_TRUE(dispParsePpg("CTRL,PPG,0", &v));
  TEST_ASSERT_EQUAL_UINT8(0, v);
  TEST_ASSERT_TRUE(dispParsePpg("CTRL,PPG,255\n", &v));
  TEST_ASSERT_EQUAL_UINT8(255, v);
  v = 9;
  TEST_ASSERT_FALSE(dispParsePpg("CTRL,PPG,256", &v));
  TEST_ASSERT_FALSE(dispParsePpg("CTRL,PPG,", &v));
  TEST_ASSERT_FALSE(dispParsePpg("CTRL,PPG,12a", &v));
  TEST_ASSERT_EQUAL_UINT8(9, v);
}

// --- Queue -----------------------------------------------------------------------

void test_fifo_empty_order_full(void)
{
  DispPpgFifo f;
  uint8_t v = 42;
  TEST_ASSERT_FALSE(f.pop(&v));
  TEST_ASSERT_EQUAL_UINT8(42, v);
  for (size_t i = 0; i < DispPpgFifo::kLen; i++) {
    TEST_ASSERT_TRUE(f.push(static_cast<uint8_t>(i)));
  }
  TEST_ASSERT_FALSE(f.push(200)); // the newest is dropped
  TEST_ASSERT_EQUAL_UINT32(1, f.dropped());
  for (size_t i = 0; i < DispPpgFifo::kLen; i++) {
    TEST_ASSERT_TRUE(f.pop(&v));
    TEST_ASSERT_EQUAL_UINT8(i, v);
  }
  TEST_ASSERT_FALSE(f.pop(&v));
  TEST_ASSERT_TRUE(f.push(7));
}

void test_fifo_capacity_across_the_end_of_the_array(void)
{
  DispPpgFifo f;
  uint8_t v = 0;
  for (int i = 0; i < 20; i++) {
    f.push(static_cast<uint8_t>(i));
  }
  for (int i = 0; i < 10; i++) {
    f.pop(&v);
  }
  for (size_t i = 0; i < DispPpgFifo::kLen - 10; i++) {
    TEST_ASSERT_TRUE(f.push(static_cast<uint8_t>(50 + i)));
  }
  TEST_ASSERT_FALSE(f.push(99));
  for (int i = 10; i < 20; i++) {
    TEST_ASSERT_TRUE(f.pop(&v));
    TEST_ASSERT_EQUAL_UINT8(i, v);
  }
}

void test_fifo_survives_counter_wraparound(void)
{
  DispPpgFifo f;
  uint8_t in = 0, out = 0, v = 0;
  for (int round = 0; round < 2000; round++) {
    const int burst = 1 + (round % 7);
    for (int i = 0; i < burst; i++) {
      TEST_ASSERT_TRUE(f.push(in++));
    }
    const int drain = (round % 3 == 0) ? burst - 1 : burst;
    for (int i = 0; i < drain; i++) {
      TEST_ASSERT_TRUE(f.pop(&v));
      TEST_ASSERT_EQUAL_UINT8(out++, v);
    }
    if (static_cast<uint8_t>(in - out) > DispPpgFifo::kLen / 2) {
      while (f.pop(&v)) {
        TEST_ASSERT_EQUAL_UINT8(out++, v);
      }
    }
  }
  while (f.pop(&v)) {
    TEST_ASSERT_EQUAL_UINT8(out++, v);
  }
  TEST_ASSERT_EQUAL_UINT8(in, out);
  TEST_ASSERT_EQUAL_UINT32(0, f.dropped());
}

void test_fifo_clear(void)
{
  DispPpgFifo f;
  uint8_t v = 0;
  f.push(1);
  f.push(2);
  f.clear();
  TEST_ASSERT_FALSE(f.pop(&v));
  TEST_ASSERT_TRUE(f.push(3));
  TEST_ASSERT_TRUE(f.pop(&v));
  TEST_ASSERT_EQUAL_UINT8(3, v);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_vit_three_fields);
  RUN_TEST(test_vit_hr_above_255_keeps_every_bit);
  RUN_TEST(test_vit_no_values_as_the_board_sends_them);
  RUN_TEST(test_vit_two_fields_and_trailing_fields);
  RUN_TEST(test_vit_rejects_malformed_and_out_of_range);
  RUN_TEST(test_probe_values_mirror_the_board);
  RUN_TEST(test_probe_parse);
  RUN_TEST(test_only_state_2_is_on_the_baby);
  RUN_TEST(test_ppg_parse);
  RUN_TEST(test_fifo_empty_order_full);
  RUN_TEST(test_fifo_capacity_across_the_end_of_the_array);
  RUN_TEST(test_fifo_survives_counter_wraparound);
  RUN_TEST(test_fifo_clear);
  return UNITY_END();
}
