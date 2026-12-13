// The WiFi of the motherBoard, pure part (E1.3).
#include <cstring>
#include <unity.h>

#include "protocol.h"
#include "wifi_policy.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

WifiCredentials creds(const char *ssid, const char *password)
{
  WifiCredentials c = {};
  strncpy(c.ssid, ssid, kWifiSsidMax);
  strncpy(c.password, password, kWifiPasswordMax);
  return c;
}

bool allZero(const void *p, size_t n)
{
  const unsigned char *b = static_cast<const unsigned char *>(p);
  for (size_t i = 0; i < n; ++i) {
    if (b[i] != 0) return false;
  }
  return true;
}

} // namespace

void test_credentials_follow_802_11(void)
{
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::Ok),
                    static_cast<int>(wifiCredentialsCheck("Hospital", "abcdefgh")));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::Ok),
                    static_cast<int>(wifiCredentialsCheck("Open", ""))); // open network
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::NoSsid),
                    static_cast<int>(wifiCredentialsCheck("", "abcdefgh")));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::SsidTooLong),
                    static_cast<int>(wifiCredentialsCheck("123456789012345678901234567890123", "")));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::Ok),
                    static_cast<int>(wifiCredentialsCheck("12345678901234567890123456789012", "")));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::BadPassword),
                    static_cast<int>(wifiCredentialsCheck("Net", "short")));
  // 63 printable characters: the longest passphrase.
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::Ok),
                    static_cast<int>(wifiCredentialsCheck(
                        "Net", "123456789012345678901234567890123456789012345678901234567890123")));
  // 64 characters only as a raw key in hexadecimal.
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::Ok),
                    static_cast<int>(wifiCredentialsCheck(
                        "Net", "0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789abcdef")));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::BadPassword),
                    static_cast<int>(wifiCredentialsCheck(
                        "Net", "0123456789abcdef0123456789ABCDEF0123456789abcdef0123456789abcdeg")));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::BadPassword),
                    static_cast<int>(wifiCredentialsCheck("Net", "tab\there!")));
}

void test_the_display_line_keeps_commas_and_spaces_in_the_password(void)
{
  WifiCredentials c;
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::Ok),
                    static_cast<int>(wifiParseHmiLine("HMI,WIFI,Ward 3,pa ss,wo rd\r\n", &c)));
  TEST_ASSERT_EQUAL_STRING("Ward 3", c.ssid);
  TEST_ASSERT_EQUAL_STRING("pa ss,wo rd", c.password); // the current firmware stops at the space
}

void test_an_open_network_from_the_display(void)
{
  WifiCredentials c;
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::Ok),
                    static_cast<int>(wifiParseHmiLine("HMI,WIFI,Guest,\n", &c)));
  TEST_ASSERT_EQUAL_STRING("Guest", c.ssid);
  TEST_ASSERT_EQUAL_STRING("", c.password);
}

void test_bad_lines_leave_nothing_behind(void)
{
  WifiCredentials c = creds("old", "oldpassword");
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::NotALine),
                    static_cast<int>(wifiParseHmiLine("HMI,WIFI_EN,1", &c)));
  TEST_ASSERT_TRUE(allZero(&c, sizeof(c)));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::NotALine),
                    static_cast<int>(wifiParseHmiLine("HMI,WIFI,onlyssid", &c)));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::NotALine),
                    static_cast<int>(wifiParseHmiLine("xHMI,WIFI,a,abcdefgh", &c)));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::NoSsid),
                    static_cast<int>(wifiParseHmiLine("HMI,WIFI,,abcdefgh", &c)));
  // A password that is checked and refused is not kept either.
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::BadPassword),
                    static_cast<int>(wifiParseHmiLine("HMI,WIFI,Net,short", &c)));
  TEST_ASSERT_TRUE(allZero(&c, sizeof(c)));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::SsidTooLong),
                    static_cast<int>(wifiParseHmiLine(
                        "HMI,WIFI,123456789012345678901234567890123,abcdefgh", &c)));
  TEST_ASSERT_EQUAL(static_cast<int>(WifiCredCheck::NotALine),
                    static_cast<int>(wifiParseHmiLine(nullptr, &c)));
}

void test_bars_follow_the_current_firmware(void)
{
  TEST_ASSERT_EQUAL_INT(4, wifiBarsFromRssi(-40));
  TEST_ASSERT_EQUAL_INT(4, wifiBarsFromRssi(-55));
  TEST_ASSERT_EQUAL_INT(3, wifiBarsFromRssi(-56));
  TEST_ASSERT_EQUAL_INT(3, wifiBarsFromRssi(-65));
  TEST_ASSERT_EQUAL_INT(2, wifiBarsFromRssi(-75));
  TEST_ASSERT_EQUAL_INT(1, wifiBarsFromRssi(-85));
  TEST_ASSERT_EQUAL_INT(0, wifiBarsFromRssi(-86));
}

void test_comm_status(void)
{
  TEST_ASSERT_EQUAL_INT(COMM_STATUS_NONE, wifiCommStatus(false, true));
  TEST_ASSERT_EQUAL_INT(COMM_STATUS_WIFI, wifiCommStatus(true, false));
  TEST_ASSERT_EQUAL_INT(COMM_STATUS_WIFI_SERVER, wifiCommStatus(true, true));
}

void test_one_attempt_every_30_s_without_link(void)
{
  WifiRetry r;
  TEST_ASSERT_TRUE(r.due(1000));   // the first at once
  TEST_ASSERT_FALSE(r.due(1001));
  TEST_ASSERT_FALSE(r.due(30999));
  TEST_ASSERT_TRUE(r.due(31000));
  r.linkUp();
  TEST_ASSERT_FALSE(r.due(100000)); // with the link up, nothing
  r.linkDown();
  TEST_ASSERT_TRUE(r.due(100000));  // the last attempt is long ago
  r.attemptNow(110000);             // new credentials: tried now
  TEST_ASSERT_FALSE(r.due(130000));
  TEST_ASSERT_TRUE(r.due(140000));
}

void test_the_retry_survives_the_clock_wrap(void)
{
  WifiRetry r;
  TEST_ASSERT_TRUE(r.due(0xFFFFF000u));
  TEST_ASSERT_FALSE(r.due(0x00001000u)); // 8 s later
  TEST_ASSERT_TRUE(r.due(0xFFFFF000u + WifiRetry::kPeriodMs));
}

// Right after a restart the first attempt often fails: the first two
// failures of an outage are retried after 2 s and 5 s, then every 30 s.
void test_the_first_two_failures_are_retried_sooner(void)
{
  WifiRetry r;
  TEST_ASSERT_TRUE(r.due(1000)); // first attempt
  r.failed(3000);                // it fails 2 s later
  TEST_ASSERT_FALSE(r.due(4999));
  TEST_ASSERT_TRUE(r.due(5000)); // 2 s after the failure
  TEST_ASSERT_FALSE(r.due(5001));
  r.failed(6000);
  TEST_ASSERT_FALSE(r.due(10999));
  TEST_ASSERT_TRUE(r.due(11000)); // 5 s after the failure
  r.failed(12000);
  // The third failure waits for the period, from the last attempt.
  TEST_ASSERT_FALSE(r.due(40999));
  TEST_ASSERT_TRUE(r.due(41000));
  r.failed(42000);
  TEST_ASSERT_FALSE(r.due(70999));
  TEST_ASSERT_TRUE(r.due(71000));
  TEST_ASSERT_EQUAL_INT(4, r.failures());

  // Once joined, the count starts again: a drop is retried at once, and the
  // failures that follow get their quick retries again.
  r.linkUp();
  TEST_ASSERT_EQUAL_INT(0, r.failures());
  r.linkDown();
  TEST_ASSERT_TRUE(r.due(200000));
  r.failed(201000);
  TEST_ASSERT_TRUE(r.due(203000));
}

// A storm of refusals settles at one attempt every 30 s.
void test_a_refusal_storm_settles_at_the_period(void)
{
  WifiRetry r;
  uint32_t now     = 0;
  int attempts     = 0;
  for (; now < 600000; now += 100) {
    if (r.due(now)) {
      attempts++;
      r.failed(now + 100); // refused at once
    }
  }
  // 1 + 2 quick, then one every 30 s over the 10 minutes.
  TEST_ASSERT_INT_WITHIN(1, 3 + 600000 / 30000 - 1, attempts);
}

// New credentials: tried now, with their own quick retries; no quick retry
// left over from the previous network fires during the attempt.
void test_new_credentials_have_their_own_quick_retries(void)
{
  WifiRetry r;
  TEST_ASSERT_TRUE(r.due(0));
  r.failed(1000); // a quick retry is waiting
  r.newNetwork(1500);
  TEST_ASSERT_EQUAL_INT(0, r.failures());
  TEST_ASSERT_FALSE(r.due(3000)); // the old quick retry is gone
  r.failed(4000);
  TEST_ASSERT_TRUE(r.due(6000));
}

void test_no_credentials_no_attempt(void)
{
  WifiCredSelector s;
  TEST_ASSERT_NULL(s.next());
  TEST_ASSERT_FALSE(s.hasStored());
}

void test_display_credentials_are_kept_only_once_they_join(void)
{
  WifiCredSelector s;
  s.setStored(creds("Home", "homepassword"));
  s.setPending(creds("Ward", "wardpassword"));
  const WifiCredentials *c = s.next();
  TEST_ASSERT_EQUAL_STRING("Ward", c->ssid);
  TEST_ASSERT_TRUE(s.lastWasPending());
  TEST_ASSERT_TRUE(s.joined("Ward"));           // store them now
  TEST_ASSERT_FALSE(s.pending());
  TEST_ASSERT_EQUAL_STRING("Ward", s.next()->ssid); // they are the stored ones
  TEST_ASSERT_FALSE(s.joined("Ward"));          // stored already: nothing to store
}

void test_display_credentials_that_never_join_give_way_to_the_stored_ones(void)
{
  WifiCredSelector s;
  s.setStored(creds("Home", "homepassword"));
  s.setPending(creds("Wrong", "wrongpassword"));
  for (int i = 0; i < WifiCredSelector::kPendingTries; ++i) {
    TEST_ASSERT_EQUAL_STRING("Wrong", s.next()->ssid);
  }
  TEST_ASSERT_EQUAL_STRING("Home", s.next()->ssid);
  TEST_ASSERT_FALSE(s.pending());
  TEST_ASSERT_FALSE(s.joined("Home"));
}

// A late address of the network being left (the stored one) must not store
// the display's credentials, which have not joined yet.
void test_an_address_of_another_network_stores_nothing(void)
{
  WifiCredSelector s;
  s.setStored(creds("Home", "homepassword"));
  s.setPending(creds("Ward", "wardpassword"));
  TEST_ASSERT_EQUAL_STRING("Ward", s.next()->ssid);
  TEST_ASSERT_FALSE(s.joined("Home"));
  TEST_ASSERT_FALSE(s.joined(nullptr));
  TEST_ASSERT_TRUE(s.pending());
  TEST_ASSERT_EQUAL_STRING("Home", s.stored().ssid); // untouched
  TEST_ASSERT_TRUE(s.joined("Ward"));
}

void test_new_display_credentials_start_their_tries_again(void)
{
  WifiCredSelector s;
  s.setPending(creds("A", "aaaaaaaa"));
  s.next();
  s.next();
  s.setPending(creds("B", "bbbbbbbb"));
  for (int i = 0; i < WifiCredSelector::kPendingTries; ++i) {
    TEST_ASSERT_EQUAL_STRING("B", s.next()->ssid);
  }
  // Nothing stored to go back to: they are kept and tried on.
  TEST_ASSERT_EQUAL_STRING("B", s.next()->ssid);
  TEST_ASSERT_TRUE(s.pending());
}

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_credentials_follow_802_11);
  RUN_TEST(test_the_display_line_keeps_commas_and_spaces_in_the_password);
  RUN_TEST(test_an_open_network_from_the_display);
  RUN_TEST(test_bad_lines_leave_nothing_behind);
  RUN_TEST(test_bars_follow_the_current_firmware);
  RUN_TEST(test_comm_status);
  RUN_TEST(test_one_attempt_every_30_s_without_link);
  RUN_TEST(test_the_retry_survives_the_clock_wrap);
  RUN_TEST(test_an_address_of_another_network_stores_nothing);
  RUN_TEST(test_the_first_two_failures_are_retried_sooner);
  RUN_TEST(test_a_refusal_storm_settles_at_the_period);
  RUN_TEST(test_new_credentials_have_their_own_quick_retries);
  RUN_TEST(test_no_credentials_no_attempt);
  RUN_TEST(test_display_credentials_are_kept_only_once_they_join);
  RUN_TEST(test_display_credentials_that_never_join_give_way_to_the_stored_ones);
  RUN_TEST(test_new_display_credentials_start_their_tries_again);
  return UNITY_END();
}
