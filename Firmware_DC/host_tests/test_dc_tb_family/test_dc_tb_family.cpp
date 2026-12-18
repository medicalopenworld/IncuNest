// Family notice attributes from ThingsBoard (E1.3, step 4).
#include <unity.h>

#include <stdio.h>
#include <string.h>

#include "tb_family.h"

void setUp(void) {}
void tearDown(void) {}

void test_a_live_update_with_both_keys(void)
{
  TbFamilyAttrs a;
  TEST_ASSERT_TRUE(tbParseFamily("{\"hand_hold_until\":1797560000000,\"family_qr_url\":\"https://x.org/f\"}", false, &a));
  TEST_ASSERT_TRUE(a.has_hold);
  TEST_ASSERT_EQUAL_DOUBLE(1797560000000.0, a.until_ms);
  TEST_ASSERT_EQUAL(FAMILY_URL_SET, a.url_action);
  TEST_ASSERT_EQUAL_STRING("https://x.org/f", a.url);
}

void test_a_live_update_of_other_keys_says_nothing(void)
{
  TbFamilyAttrs a;
  TEST_ASSERT_FALSE(tbParseFamily("{\"fw_title\":\"IncuNest_HW19\"}", false, &a));
  TEST_ASSERT_FALSE(a.has_hold);
  TEST_ASSERT_EQUAL(FAMILY_URL_KEEP, a.url_action);
}

void test_in_the_answer_an_absent_url_was_deleted(void)
{
  TbFamilyAttrs a;
  TEST_ASSERT_TRUE(tbParseFamily("{\"shared\":{\"hand_hold_until\":5}}", true, &a));
  TEST_ASSERT_TRUE(a.has_hold);
  TEST_ASSERT_EQUAL(FAMILY_URL_CLEAR, a.url_action);
  TEST_ASSERT_TRUE(tbParseFamily("{}", true, &a));
  TEST_ASSERT_FALSE(a.has_hold);
  TEST_ASSERT_EQUAL(FAMILY_URL_CLEAR, a.url_action);
}

void test_an_escaped_slash_is_read(void)
{
  TbFamilyAttrs a;
  TEST_ASSERT_TRUE(tbParseFamily("{\"shared\":{\"family_qr_url\":\"https:\\/\\/x.org\\/f\"}}", true, &a));
  TEST_ASSERT_EQUAL_STRING("https://x.org/f", a.url);
}

void test_a_url_too_long_or_not_text(void)
{
  char json[200];
  char url[FAMILY_URL_MAX + 2];
  memset(url, 'a', sizeof(url) - 1);
  url[sizeof(url) - 1] = '\0';
  snprintf(json, sizeof(json), "{\"family_qr_url\":\"%s\"}", url);
  TbFamilyAttrs a;
  TEST_ASSERT_TRUE(tbParseFamily(json, false, &a));
  TEST_ASSERT_EQUAL(FAMILY_URL_SET, a.url_action);
  TEST_ASSERT_EQUAL_STRING("", a.url);
  TEST_ASSERT_TRUE(tbParseFamily("{\"family_qr_url\":null}", false, &a));
  TEST_ASSERT_EQUAL(FAMILY_URL_CLEAR, a.url_action);
}

void test_a_live_deletion_of_the_url(void)
{
  TbFamilyAttrs a;
  TEST_ASSERT_TRUE(tbParseFamily("{\"deleted\":[\"family_qr_url\"]}", false, &a));
  TEST_ASSERT_EQUAL(FAMILY_URL_CLEAR, a.url_action);
  TEST_ASSERT_FALSE(tbParseFamily("{\"deleted\":[\"fw_title\"]}", false, &a));
  TEST_ASSERT_FALSE(tbParseFamily("not json", false, &a));
}

void test_the_request_and_its_answer(void)
{
  char t[64];
  TEST_ASSERT_GREATER_THAN(0, tbFamilyRequestTopic(3, t, sizeof(t)));
  TEST_ASSERT_EQUAL_STRING("v1/devices/me/attributes/request/1000000003", t);
  const char *ours  = "v1/devices/me/attributes/response/1000000003";
  const char *other = "v1/devices/me/attributes/response/7";
  TEST_ASSERT_TRUE(tbIsFamilyResponse(ours, strlen(ours)));
  TEST_ASSERT_FALSE(tbIsFamilyResponse(other, strlen(other)));
  TEST_ASSERT_FALSE(tbIsFamilyResponse("v1/devices/me/attributes", 24));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_a_live_update_with_both_keys);
  RUN_TEST(test_a_live_update_of_other_keys_says_nothing);
  RUN_TEST(test_in_the_answer_an_absent_url_was_deleted);
  RUN_TEST(test_an_escaped_slash_is_read);
  RUN_TEST(test_a_url_too_long_or_not_text);
  RUN_TEST(test_a_live_deletion_of_the_url);
  RUN_TEST(test_the_request_and_its_answer);
  return UNITY_END();
}
