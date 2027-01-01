// Server-side RPC of ThingsBoard, pure part (E1.3, step 4).
#include <unity.h>

#include <stdio.h>
#include <string.h>

#include "tb_rpc.h"

void setUp(void) {}
void tearDown(void) {}

static bool idOf(const char *topic, char *id, size_t len)
{
  return tbRpcRequestId(topic, strlen(topic), id, len);
}

void test_the_request_id_is_taken_from_the_topic(void)
{
  char id[16];
  TEST_ASSERT_TRUE(idOf("v1/devices/me/rpc/request/17", id, sizeof(id)));
  TEST_ASSERT_EQUAL_STRING("17", id);
  TEST_ASSERT_FALSE(idOf("v1/devices/me/rpc/request/", id, sizeof(id)));
  TEST_ASSERT_FALSE(idOf("v1/devices/me/rpc/request/1a", id, sizeof(id)));
  TEST_ASSERT_FALSE(idOf("v1/devices/me/attributes", id, sizeof(id)));
  TEST_ASSERT_FALSE(idOf("v1/devices/me/rpc/request/1234567890123", id, sizeof(id)));
  char small[3];
  TEST_ASSERT_FALSE(idOf("v1/devices/me/rpc/request/123", small, sizeof(small)));
}

void test_a_topic_without_terminator_is_read_by_its_length(void)
{
  const char topic[] = "v1/devices/me/rpc/request/42XYZ";
  char id[16];
  TEST_ASSERT_TRUE(tbRpcRequestId(topic, strlen(topic) - 3, id, sizeof(id)));
  TEST_ASSERT_EQUAL_STRING("42", id);
}

void test_the_methods_of_the_current_firmware(void)
{
  char m[16];
  TEST_ASSERT_EQUAL(TbRpcMethod::Restart, tbParseRpc("{\"method\":\"restart\",\"params\":{}}", nullptr, m, sizeof(m)));
  TEST_ASSERT_EQUAL_STRING("restart", m);
  TEST_ASSERT_EQUAL(TbRpcMethod::CheckOta, tbParseRpc("{\"method\":\"checkOta\"}", nullptr, m, sizeof(m)));
  TEST_ASSERT_EQUAL(TbRpcMethod::CapturePpg, tbParseRpc("{\"method\":\"capturePPG\"}", nullptr, m, sizeof(m)));
  TEST_ASSERT_EQUAL(TbRpcMethod::Unknown, tbParseRpc("{\"method\":\"getTime\"}", nullptr, m, sizeof(m)));
  TEST_ASSERT_EQUAL_STRING("getTime", m);
  TEST_ASSERT_EQUAL(TbRpcMethod::Invalid, tbParseRpc("{\"params\":{}}", nullptr, m, sizeof(m)));
  TEST_ASSERT_EQUAL_STRING("", m);
  TEST_ASSERT_EQUAL(TbRpcMethod::Invalid, tbParseRpc("restart", nullptr, m, sizeof(m)));
  TEST_ASSERT_EQUAL(TbRpcMethod::Invalid, tbParseRpc(nullptr, nullptr, m, sizeof(m)));
}

void test_set_wifi_takes_its_credentials(void)
{
  TbRpcWifi w;
  TEST_ASSERT_EQUAL(TbRpcMethod::SetWifi,
                    tbParseRpc("{\"method\":\"setWifi\",\"params\":{\"ssid\":\"Net \\\"A\\\"\",\"password\":\"p/w\\\\1 2345\"}}",
                               &w, nullptr, 0));
  TEST_ASSERT_TRUE(w.valid);
  TEST_ASSERT_EQUAL_STRING("Net \"A\"", w.ssid);
  TEST_ASSERT_EQUAL_STRING("p/w\\1 2345", w.password);
}

void test_set_wifi_refuses_what_the_current_firmware_refuses(void)
{
  TbRpcWifi w;
  tbParseRpc("{\"method\":\"setWifi\",\"params\":{\"ssid\":\"\",\"password\":\"abcdefgh\"}}", &w, nullptr, 0);
  TEST_ASSERT_FALSE(w.valid);
  tbParseRpc("{\"method\":\"setWifi\",\"params\":{\"ssid\":\"a\"}}", &w, nullptr, 0);
  TEST_ASSERT_FALSE(w.valid);
  TEST_ASSERT_EQUAL_STRING("", w.ssid); // nothing half kept
  tbParseRpc("{\"method\":\"setWifi\"}", &w, nullptr, 0);
  TEST_ASSERT_FALSE(w.valid);
  tbParseRpc("{\"method\":\"setWifi\",\"params\":{\"ssid\":\"a\\u0041\",\"password\":\"abcdefgh\"}}", &w, nullptr, 0);
  TEST_ASSERT_FALSE(w.valid);
  // No open network by this order: the password is needed, as there.
  tbParseRpc("{\"method\":\"setWifi\",\"params\":{\"ssid\":\"a\",\"password\":\"\"}}", &w, nullptr, 0);
  TEST_ASSERT_FALSE(w.valid);
  // 64 characters: one more than the current firmware takes.
  char json[200];
  strcpy(json, "{\"method\":\"setWifi\",\"params\":{\"ssid\":\"");
  for (int i = 0; i < 64; i++) {
    strcat(json, "s");
  }
  strcat(json, "\",\"password\":\"abcdefgh\"}}");
  tbParseRpc(json, &w, nullptr, 0);
  TEST_ASSERT_FALSE(w.valid);
}

// PRB-149: the current firmware takes any 1 to 63 characters each; here the
// order passes the same check as the credentials that come from the display.
static bool setWifiValid(const char *ssid, const char *password, TbRpcWifi *w)
{
  char json[kTbRpcPayloadMax];
  snprintf(json, sizeof(json), "{\"method\":\"setWifi\",\"params\":{\"ssid\":\"%s\",\"password\":\"%s\"}}", ssid,
           password);
  TEST_ASSERT_EQUAL(TbRpcMethod::SetWifi, tbParseRpc(json, w, nullptr, 0));
  return w->valid;
}

void test_set_wifi_refuses_credentials_no_network_can_have(void)
{
  TbRpcWifi w;
  // The limits themselves pass: 32 bytes of SSID, 8 and 63 of password.
  TEST_ASSERT_TRUE(setWifiValid("12345678901234567890123456789012", "abcdefgh", &w));
  TEST_ASSERT_EQUAL_STRING("12345678901234567890123456789012", w.ssid);
  TEST_ASSERT_TRUE(setWifiValid("Net", "123456789012345678901234567890123456789012345678901234567890123", &w));
  // A password shorter than 8: no WPA network has one.
  TEST_ASSERT_FALSE(setWifiValid("Net", "x", &w));
  TEST_ASSERT_FALSE(setWifiValid("Net", "1234567", &w));
  TEST_ASSERT_EQUAL_STRING("", w.ssid); // nothing half kept
  TEST_ASSERT_EQUAL_STRING("", w.password);
  // An SSID of 33 bytes: it was cut to 32 and tried.
  TEST_ASSERT_FALSE(setWifiValid("123456789012345678901234567890123", "abcdefgh", &w));
  TEST_ASSERT_EQUAL_STRING("", w.ssid);
  // A byte that is not printable ASCII in the password (here an n with tilde
  // in UTF-8): a WPA passphrase is 8 to 63 printable ASCII characters.
  TEST_ASSERT_FALSE(setWifiValid("Net", "contrase\xC3\xB1" "a1", &w));
}

void test_the_answer_and_its_topic(void)
{
  char out[96];
  TEST_ASSERT_EQUAL_UINT(29, tbRpcResponseTopic("17", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("v1/devices/me/rpc/response/17", out);
  tbRpcAnswer("restarting", nullptr, out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"restarting\"}", out);
  tbRpcAnswer("refused", "temperature_control_active", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING("{\"status\":\"refused\",\"reason\":\"temperature_control_active\"}", out);
  char small[8];
  TEST_ASSERT_EQUAL_UINT(0, tbRpcAnswer("restarting", nullptr, small, sizeof(small)));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_request_id_is_taken_from_the_topic);
  RUN_TEST(test_a_topic_without_terminator_is_read_by_its_length);
  RUN_TEST(test_the_methods_of_the_current_firmware);
  RUN_TEST(test_set_wifi_takes_its_credentials);
  RUN_TEST(test_set_wifi_refuses_what_the_current_firmware_refuses);
  RUN_TEST(test_set_wifi_refuses_credentials_no_network_can_have);
  RUN_TEST(test_the_answer_and_its_topic);
  return UNITY_END();
}
