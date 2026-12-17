// What the motherBoard tells the display about the pulse oximeter
// (spo2_link.h): the state of the probe, the vitals and the waveform.
#include <cmath>
#include <string>
#include <unity.h>
#include <vector>

#include "spo2_link.h"

namespace {

std::vector<std::string> g_sent;
void send(const char *line)
{
  g_sent.emplace_back(line);
}

Spo2Reading applied(float ppg = 0.0f, float hr = 128.4f, float spo2 = 96.6f, float pi = 1.254f)
{
  Spo2Reading r = {};
  r.probe     = kSpo2ProbeApplied;
  r.ppg_disp  = ppg;
  r.hr_disp   = hr;
  r.spo2_disp = spo2;
  r.pi_disp   = pi;
  return r;
}

Spo2Reading off(uint8_t state)
{
  Spo2Reading r = spo2NoReading();
  r.probe       = state;
  return r;
}

int count(const char *prefix)
{
  int n = 0;
  for (const std::string &s : g_sent) {
    if (s.rfind(prefix, 0) == 0) {
      n++;
    }
  }
  return n;
}

} // namespace

void setUp(void)
{
  g_sent.clear();
}
void tearDown(void) {}

void test_the_waveform_byte(void)
{
  TEST_ASSERT_EQUAL_UINT8(128, spo2PpgByte(0.0f));
  TEST_ASSERT_EQUAL_UINT8(255, spo2PpgByte(1.0f));
  TEST_ASSERT_EQUAL_UINT8(1, spo2PpgByte(-1.0f));
  TEST_ASSERT_EQUAL_UINT8(192, spo2PpgByte(0.5f)); // 128 + 63.5 rounded away from zero
  TEST_ASSERT_EQUAL_UINT8(64, spo2PpgByte(-0.5f));
  // Out of the contract of the library: limited, never garbage.
  TEST_ASSERT_EQUAL_UINT8(255, spo2PpgByte(1.5f));
  TEST_ASSERT_EQUAL_UINT8(0, spo2PpgByte(-1.5f));
  TEST_ASSERT_EQUAL_UINT8(255, spo2PpgByte(1e30f));
  TEST_ASSERT_EQUAL_UINT8(0, spo2PpgByte(-1e30f));
  // No value: the baseline.
  TEST_ASSERT_EQUAL_UINT8(128, spo2PpgByte(NAN));
  TEST_ASSERT_EQUAL_UINT8(128, spo2PpgByte(INFINITY));
  TEST_ASSERT_EQUAL_UINT8(128, spo2PpgByte(-INFINITY));
}

void test_no_reading_is_a_disconnected_probe_with_no_values(void)
{
  const Spo2Reading r = spo2NoReading();
  TEST_ASSERT_EQUAL_UINT8(kSpo2ProbeDisconnected, r.probe);
  TEST_ASSERT_TRUE(std::isnan(r.ppg_disp));
  TEST_ASSERT_TRUE(std::isnan(r.hr_disp));
  TEST_ASSERT_TRUE(std::isnan(r.spo2_disp));
  TEST_ASSERT_TRUE(std::isnan(r.pi_disp));
}

void test_a_change_of_the_probe_goes_out_at_once(void)
{
  Spo2Link link(send);
  // Disconnected from the start: nothing to tell on a poll.
  link.poll(off(0), 1, 100);
  TEST_ASSERT_EQUAL_INT(0, count("CTRL,PROBE"));

  link.poll(off(4), 2, 120);
  TEST_ASSERT_EQUAL_STRING("CTRL,PROBE,4\n", g_sent.back().c_str());
  link.poll(off(4), 3, 140);
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PROBE"));

  link.poll(applied(), 4, 160);
  TEST_ASSERT_EQUAL_INT(2, count("CTRL,PROBE"));
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PROBE,2\n"));

  link.poll(off(0), 5, 180);
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PROBE,0\n"));
  TEST_ASSERT_EQUAL_UINT32(3, link.counters().probe_lines);
}

void test_the_display_asks_and_gets_the_state_even_unchanged(void)
{
  Spo2Link link(send);
  link.poll(applied(), 1, 100);
  g_sent.clear();

  link.requestProbe();
  link.poll(applied(), 1, 110); // same sample: no waveform line
  TEST_ASSERT_EQUAL_size_t(1, g_sent.size());
  TEST_ASSERT_EQUAL_STRING("CTRL,PROBE,2\n", g_sent[0].c_str());
  // Asked once, told once.
  link.poll(applied(), 1, 120);
  TEST_ASSERT_EQUAL_size_t(1, g_sent.size());

  // Also with the probe never seen applied.
  Spo2Link other(send);
  g_sent.clear();
  other.requestProbe();
  other.poll(off(0), 1, 5);
  TEST_ASSERT_EQUAL_STRING("CTRL,PROBE,0\n", g_sent.back().c_str());
}

void test_without_the_probe_the_state_is_repeated_every_two_seconds(void)
{
  Spo2Link link(send);
  // The first second tells the display where the probe stands.
  link.poll(off(0), 1, 10);
  link.second(off(0), 1000);
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PROBE,0\n"));
  link.second(off(0), 2000);
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PROBE,0\n"));
  link.second(off(0), 3000);
  TEST_ASSERT_EQUAL_INT(2, count("CTRL,PROBE,0\n"));
  // No vitals and no waveform without the probe.
  link.poll(off(0), 2, 3010);
  TEST_ASSERT_EQUAL_INT(0, count("CTRL,VIT"));
  TEST_ASSERT_EQUAL_INT(0, count("CTRL,PPG"));

  // A change resets the two seconds.
  link.poll(off(3), 3, 3500);
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PROBE,3\n"));
  link.second(off(3), 4000);
  link.second(off(3), 5000);
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PROBE,3\n"));
  link.second(off(3), 6000);
  TEST_ASSERT_EQUAL_INT(2, count("CTRL,PROBE,3\n"));
}

void test_the_repeat_survives_the_wrap_of_the_clock(void)
{
  Spo2Link link(send);
  link.poll(off(4), 1, 0xFFFFFC00u); // sent 1024 ms before the wrap
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PROBE,4\n"));
  link.second(off(4), 0xFFFFFF00u); // 768 ms later
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PROBE,4\n"));
  link.second(off(4), 0x000003E8u); // 2024 ms later, past the wrap
  TEST_ASSERT_EQUAL_INT(2, count("CTRL,PROBE,4\n"));
}

void test_with_the_probe_applied_the_vitals_go_once_a_second(void)
{
  Spo2Link link(send);
  link.poll(applied(), 1, 100);
  g_sent.clear();

  link.second(applied(), 1000);
  TEST_ASSERT_EQUAL_size_t(1, g_sent.size());
  TEST_ASSERT_EQUAL_STRING("CTRL,VIT,128,97,1.25\n", g_sent[0].c_str());
  // The state is not repeated while applied, however long.
  for (uint32_t t = 2000; t <= 10000; t += 1000) {
    link.second(applied(), t);
  }
  TEST_ASSERT_EQUAL_INT(0, count("CTRL,PROBE"));
  TEST_ASSERT_EQUAL_INT(10, count("CTRL,VIT"));
  TEST_ASSERT_EQUAL_UINT32(10, link.counters().vit_lines);
}

void test_a_quantity_without_value_travels_as_zero(void)
{
  Spo2Link link(send);
  link.poll(applied(), 1, 100);
  g_sent.clear();

  // Just applied: the waveform is there, the numbers are not yet.
  link.second(applied(0.2f, NAN, NAN, NAN), 1000);
  TEST_ASSERT_EQUAL_STRING("CTRL,VIT,0,0,0.00\n", g_sent.back().c_str());
  // Each on its own.
  link.second(applied(0.2f, 141.0f, NAN, 0.31f), 2000);
  TEST_ASSERT_EQUAL_STRING("CTRL,VIT,141,0,0.31\n", g_sent.back().c_str());
  // Out of range is no value either.
  link.second(applied(0.2f, 301.0f, 100.4f, 100.5f), 3000);
  TEST_ASSERT_EQUAL_STRING("CTRL,VIT,0,0,0.00\n", g_sent.back().c_str());
  link.second(applied(0.2f, 300.0f, 100.0f, 100.0f), 4000);
  TEST_ASSERT_EQUAL_STRING("CTRL,VIT,300,100,100.00\n", g_sent.back().c_str());
}

void test_one_line_of_waveform_for_each_new_sample(void)
{
  Spo2Link link(send);
  link.poll(applied(0.0f), 7, 100);
  TEST_ASSERT_EQUAL_STRING("CTRL,PPG,128\n", g_sent.back().c_str());
  // The same sample seen again: nothing.
  link.poll(applied(0.0f), 7, 110);
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PPG"));
  link.poll(applied(1.0f), 8, 120);
  TEST_ASSERT_EQUAL_STRING("CTRL,PPG,255\n", g_sent.back().c_str());
  link.poll(applied(-1.0f), 9, 140);
  TEST_ASSERT_EQUAL_STRING("CTRL,PPG,1\n", g_sent.back().c_str());
  // A sample without value keeps the cadence, on the baseline.
  link.poll(applied(NAN), 10, 160);
  TEST_ASSERT_EQUAL_STRING("CTRL,PPG,128\n", g_sent.back().c_str());
  TEST_ASSERT_EQUAL_UINT32(4, link.counters().ppg_lines);

  // The probe comes off: the state, and no more waveform.
  link.poll(off(4), 11, 180);
  link.poll(off(4), 12, 200);
  TEST_ASSERT_EQUAL_INT(4, count("CTRL,PPG"));
  TEST_ASSERT_EQUAL_STRING("CTRL,PROBE,4\n", g_sent.back().c_str());
}

void test_the_first_sample_counts_whatever_its_number(void)
{
  // The sequence may be at any number when the link starts, 0 included.
  Spo2Link link(send);
  link.poll(applied(0.5f), 0, 100);
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PPG,192\n"));
  link.poll(applied(0.5f), 0, 120);
  TEST_ASSERT_EQUAL_INT(1, count("CTRL,PPG"));
}

void test_a_stalled_afe_reads_as_a_probe_taken_off(void)
{
  // The driver replaces a sample that is too old by "no reading".
  Spo2Link link(send);
  link.poll(applied(0.3f), 1, 100);
  link.second(applied(0.3f), 1000);
  g_sent.clear();

  link.poll(spo2NoReading(), 2, 1200);
  TEST_ASSERT_EQUAL_size_t(1, g_sent.size());
  TEST_ASSERT_EQUAL_STRING("CTRL,PROBE,0\n", g_sent[0].c_str());
  link.second(spo2NoReading(), 2000);
  TEST_ASSERT_EQUAL_INT(0, count("CTRL,VIT"));
  link.second(spo2NoReading(), 4000);
  TEST_ASSERT_EQUAL_INT(2, count("CTRL,PROBE,0\n"));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_waveform_byte);
  RUN_TEST(test_no_reading_is_a_disconnected_probe_with_no_values);
  RUN_TEST(test_a_change_of_the_probe_goes_out_at_once);
  RUN_TEST(test_the_display_asks_and_gets_the_state_even_unchanged);
  RUN_TEST(test_without_the_probe_the_state_is_repeated_every_two_seconds);
  RUN_TEST(test_the_repeat_survives_the_wrap_of_the_clock);
  RUN_TEST(test_with_the_probe_applied_the_vitals_go_once_a_second);
  RUN_TEST(test_a_quantity_without_value_travels_as_zero);
  RUN_TEST(test_one_line_of_waveform_for_each_new_sample);
  RUN_TEST(test_the_first_sample_counts_whatever_its_number);
  RUN_TEST(test_a_stalled_afe_reads_as_a_probe_taken_off);
  return UNITY_END();
}
