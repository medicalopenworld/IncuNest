// Registration of the unit in ThingsBoard, pure part (E1.3, step 3).
#include <unity.h>

#include <stdio.h>
#include <string.h>

#include "tb_provision.h"

void setUp(void) {}
void tearDown(void) {}

// ---- Device name: the same as the current firmware -------------------------

void test_the_device_name_is_the_one_of_the_current_firmware(void)
{
  char name[32];
  TEST_ASSERT_EQUAL_UINT(13, tbDeviceName(1234, 0, name, sizeof(name)));
  TEST_ASSERT_EQUAL_STRING("IncuNest-1234", name);
  TEST_ASSERT_EQUAL_UINT(15, tbDeviceName(1234, 2, name, sizeof(name)));
  TEST_ASSERT_EQUAL_STRING("IncuNest-1234_2", name);
  tbDeviceName(0, 0, name, sizeof(name));
  TEST_ASSERT_EQUAL_STRING("IncuNest-0", name);
}

void test_a_name_that_does_not_fit_is_empty(void)
{
  char name[10];
  TEST_ASSERT_EQUAL_UINT(0, tbDeviceName(1234, 0, name, sizeof(name)));
  TEST_ASSERT_EQUAL_STRING("", name);
}

// ---- Request ----------------------------------------------------------------

void test_the_request_carries_name_key_and_secret(void)
{
  char out[160];
  const size_t n = tbProvisionRequest("IncuNest-7", "k1", "s1", out, sizeof(out));
  TEST_ASSERT_EQUAL_STRING(
      "{\"deviceName\":\"IncuNest-7\",\"provisionDeviceKey\":\"k1\",\"provisionDeviceSecret\":\"s1\"}",
      out);
  TEST_ASSERT_EQUAL_UINT(strlen(out), n);
}

void test_the_request_escapes_its_strings(void)
{
  char out[160];
  TEST_ASSERT_NOT_EQUAL(0, tbProvisionRequest("a\"b", "c\\d", "e\nf", out, sizeof(out)));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"a\\\"b\""));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"c\\\\d\""));
  TEST_ASSERT_NOT_NULL(strstr(out, "\"e\\u000af\""));
}

void test_a_request_without_secrets_or_room_is_not_made(void)
{
  char out[160];
  TEST_ASSERT_EQUAL_UINT(0, tbProvisionRequest("IncuNest-7", "", "s", out, sizeof(out)));
  TEST_ASSERT_EQUAL_UINT(0, tbProvisionRequest("IncuNest-7", "k", nullptr, out, sizeof(out)));
  char small[40];
  TEST_ASSERT_EQUAL_UINT(0, tbProvisionRequest("IncuNest-7", "key", "secret", small, sizeof(small)));
  // Nothing of the secret is left in a buffer that was too small.
  for (char c : small) {
    TEST_ASSERT_EQUAL_CHAR(0, c);
  }
}

// ---- Answer -----------------------------------------------------------------

void test_an_access_token_is_taken(void)
{
  char token[kTbTokenMax + 1];
  const TbProvisionAnswer a = tbParseProvisionResponse(
      "{\"credentialsType\":\"ACCESS_TOKEN\",\"credentialsValue\":\"AbC123xyz\",\"status\":\"SUCCESS\"}",
      token);
  TEST_ASSERT_EQUAL(TbProvisionAnswer::Token, a);
  TEST_ASSERT_EQUAL_STRING("AbC123xyz", token);
}

void test_mqtt_basic_keeps_the_user_name_as_the_current_firmware(void)
{
  char token[kTbTokenMax + 1];
  const TbProvisionAnswer a = tbParseProvisionResponse(
      "{ \"status\" : \"SUCCESS\", \"credentialsType\" : \"MQTT_BASIC\", \"credentialsValue\" : "
      "{\"clientId\":\"c\",\"userName\":\"u42\",\"password\":\"p\"} }",
      token);
  TEST_ASSERT_EQUAL(TbProvisionAnswer::Token, a);
  TEST_ASSERT_EQUAL_STRING("u42", token);
}

void test_a_refusal_is_refused(void)
{
  char token[kTbTokenMax + 1] = "old";
  TEST_ASSERT_EQUAL(TbProvisionAnswer::Refused,
                    tbParseProvisionResponse(
                        "{\"errorMsg\":\"Failed to provision device!\",\"status\":\"FAILURE\"}", token));
  TEST_ASSERT_EQUAL_STRING("", token);
}

void test_answers_that_are_not_a_token(void)
{
  char token[kTbTokenMax + 1];
  TEST_ASSERT_EQUAL(TbProvisionAnswer::Unexpected,
                    tbParseProvisionResponse(
                        "{\"status\":\"SUCCESS\",\"credentialsType\":\"X509_CERTIFICATE\"}", token));
  TEST_ASSERT_EQUAL(TbProvisionAnswer::Malformed, tbParseProvisionResponse("", token));
  TEST_ASSERT_EQUAL(TbProvisionAnswer::Malformed, tbParseProvisionResponse("{\"status\":", token));
  TEST_ASSERT_EQUAL(TbProvisionAnswer::Malformed,
                    tbParseProvisionResponse(
                        "{\"status\":\"SUCCESS\",\"credentialsType\":\"ACCESS_TOKEN\"}", token));
  TEST_ASSERT_EQUAL(TbProvisionAnswer::Malformed,
                    tbParseProvisionResponse("{\"status\":\"SUCCESS\",\"credentialsType\":"
                                             "\"ACCESS_TOKEN\",\"credentialsValue\":\"\"}",
                                             token));
  // Cut in the middle of the token.
  TEST_ASSERT_EQUAL(TbProvisionAnswer::Malformed,
                    tbParseProvisionResponse("{\"status\":\"SUCCESS\",\"credentialsType\":"
                                             "\"ACCESS_TOKEN\",\"credentialsValue\":\"AbC",
                                             token));
  TEST_ASSERT_EQUAL_STRING("", token);
}

void test_a_token_that_does_not_fit_is_not_cut(void)
{
  char json[200];
  char longtok[kTbTokenMax + 2];
  memset(longtok, 'a', sizeof(longtok) - 1);
  longtok[sizeof(longtok) - 1] = '\0';
  snprintf(json, sizeof(json),
           "{\"status\":\"SUCCESS\",\"credentialsType\":\"ACCESS_TOKEN\",\"credentialsValue\":\"%s\"}",
           longtok);
  char token[kTbTokenMax + 1];
  TEST_ASSERT_EQUAL(TbProvisionAnswer::Malformed, tbParseProvisionResponse(json, token));
  TEST_ASSERT_EQUAL_STRING("", token);
}

// ---- Policy -----------------------------------------------------------------

void test_three_refusals_walk_the_names_then_it_stops(void)
{
  TbProvisionPolicy p;
  uint32_t t = 1000;
  for (unsigned i = 0; i <= kTbProvisionMaxRetries; ++i) {
    TEST_ASSERT_TRUE(p.due(t));
    TEST_ASSERT_EQUAL_UINT(i, p.retry()); // IncuNest-<sn>, then _1, _2, _3
    p.sent(t);
    TEST_ASSERT_FALSE(p.due(t + 10));
    p.answer(TbProvisionAnswer::Refused);
    t += 100;
  }
  TEST_ASSERT_TRUE(p.exhausted());
  TEST_ASSERT_FALSE(p.due(t + 10u * TbProvisionPolicy::kAnswerTimeoutMs));
  TEST_ASSERT_FALSE(p.registered());
}

void test_a_token_ends_the_registration(void)
{
  TbProvisionPolicy p;
  p.sent(0);
  p.answer(TbProvisionAnswer::Refused);
  p.sent(10);
  p.answer(TbProvisionAnswer::Token);
  TEST_ASSERT_TRUE(p.registered());
  TEST_ASSERT_EQUAL_UINT(1, p.retry());
  TEST_ASSERT_FALSE(p.due(100000));
}

void test_no_answer_or_a_bad_one_asks_again_under_the_same_name(void)
{
  TbProvisionPolicy p;
  p.sent(5000);
  TEST_ASSERT_FALSE(p.due(5000 + TbProvisionPolicy::kAnswerTimeoutMs - 1));
  TEST_ASSERT_TRUE(p.due(5000 + TbProvisionPolicy::kAnswerTimeoutMs));
  p.answer(TbProvisionAnswer::Malformed);
  TEST_ASSERT_EQUAL_UINT(0, p.retry());
  TEST_ASSERT_FALSE(p.registered());
  // The timeout also works across the wrap of the millisecond counter.
  TbProvisionPolicy q;
  q.sent(0xFFFFF000u);
  TEST_ASSERT_FALSE(q.due(0x00000010u));
  TEST_ASSERT_TRUE(q.due(0xFFFFF000u + TbProvisionPolicy::kAnswerTimeoutMs));
}

void test_an_answer_nobody_asked_for_changes_nothing(void)
{
  TbProvisionPolicy p;
  p.answer(TbProvisionAnswer::Refused);
  p.answer(TbProvisionAnswer::Token);
  TEST_ASSERT_EQUAL_UINT(0, p.retry());
  TEST_ASSERT_FALSE(p.registered());
  TEST_ASSERT_TRUE(p.due(0));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_device_name_is_the_one_of_the_current_firmware);
  RUN_TEST(test_a_name_that_does_not_fit_is_empty);
  RUN_TEST(test_the_request_carries_name_key_and_secret);
  RUN_TEST(test_the_request_escapes_its_strings);
  RUN_TEST(test_a_request_without_secrets_or_room_is_not_made);
  RUN_TEST(test_an_access_token_is_taken);
  RUN_TEST(test_mqtt_basic_keeps_the_user_name_as_the_current_firmware);
  RUN_TEST(test_a_refusal_is_refused);
  RUN_TEST(test_answers_that_are_not_a_token);
  RUN_TEST(test_a_token_that_does_not_fit_is_not_cut);
  RUN_TEST(test_three_refusals_walk_the_names_then_it_stops);
  RUN_TEST(test_a_token_ends_the_registration);
  RUN_TEST(test_no_answer_or_a_bad_one_asks_again_under_the_same_name);
  RUN_TEST(test_an_answer_nobody_asked_for_changes_nothing);
  return UNITY_END();
}
