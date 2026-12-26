// Activation of the unit's Onomondo SIM, pure part (E1.4).
#include <cstring>
#include <unity.h>

#include "modem_link.h"
#include "sim_activation.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

void test_iccid_from_the_modem_answer(void)
{
  char out[kSimIccidMax + 1];
  TEST_ASSERT_TRUE(simIccidFrom("89457300000051200890", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("89457300000051200890", out);
  TEST_ASSERT_TRUE(simIccidFrom("\r\n+CCID: 8945730000005120079\r\n", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("8945730000005120079", out);
  TEST_ASSERT_TRUE(simIccidFrom("AT+CCID 12 89457300000051200304", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("89457300000051200304", out);
  TEST_ASSERT_FALSE(simIccidFrom("ERROR", out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(simIccidFrom("123456789012345678901234", out, sizeof(out)));
  TEST_ASSERT_FALSE(simIccidFrom(nullptr, out, sizeof(out)));
  char small[8];
  TEST_ASSERT_FALSE(simIccidFrom("89457300000051200890", small, sizeof(small)));
}

void test_only_onomondo_iccids(void)
{
  TEST_ASSERT_TRUE(simIccidIsOnomondo("89457300000051200890"));
  TEST_ASSERT_TRUE(simIccidIsOnomondo("8945730000005120089"));
  TEST_ASSERT_FALSE(simIccidIsOnomondo("89340100000051200890"));
  TEST_ASSERT_FALSE(simIccidIsOnomondo("894573000000512008"));
  TEST_ASSERT_FALSE(simIccidIsOnomondo("8945730000005120089x"));
  TEST_ASSERT_FALSE(simIccidIsOnomondo(""));
  TEST_ASSERT_FALSE(simIccidIsOnomondo(nullptr));
}

void test_key_shape(void)
{
  TEST_ASSERT_TRUE(simKeyLooksValid("abcdEFGH1234-_.:"));
  TEST_ASSERT_FALSE(simKeyLooksValid(""));
  TEST_ASSERT_FALSE(simKeyLooksValid("short"));
  TEST_ASSERT_FALSE(simKeyLooksValid("has a space in it"));
  TEST_ASSERT_FALSE(simKeyLooksValid("line\nbreak123"));
  TEST_ASSERT_FALSE(simKeyLooksValid(nullptr));
  char longKey[kSimKeyMax + 2];
  memset(longKey, 'k', sizeof(longKey) - 1);
  longKey[sizeof(longKey) - 1] = '\0';
  TEST_ASSERT_FALSE(simKeyLooksValid(longKey));
  longKey[kSimKeyMax] = '\0';
  TEST_ASSERT_TRUE(simKeyLooksValid(longKey));
}

void test_parse_activated(void)
{
  bool v = false;
  TEST_ASSERT_TRUE(simParseActivated("{\"id\":\"005120089\",\"activated\":true}", &v));
  TEST_ASSERT_TRUE(v);
  TEST_ASSERT_TRUE(simParseActivated("{\"activated\" :  false, \"x\":1}", &v));
  TEST_ASSERT_FALSE(v);
  // Chunked: the size lines in between do not touch the field.
  TEST_ASSERT_TRUE(simParseActivated("1a\r\n{\"iccid\":\"8945\",\r\n12\r\n\"activated\":true}\r\n0\r\n", &v));
  TEST_ASSERT_TRUE(v);
  TEST_ASSERT_FALSE(simParseActivated("{\"activated\":null}", &v));
  TEST_ASSERT_FALSE(simParseActivated("{\"other\":true}", &v));
  TEST_ASSERT_FALSE(simParseActivated(nullptr, &v));
}

void test_transient_statuses(void)
{
  TEST_ASSERT_TRUE(simStatusTransient(0));
  TEST_ASSERT_TRUE(simStatusTransient(408));
  TEST_ASSERT_TRUE(simStatusTransient(429));
  TEST_ASSERT_TRUE(simStatusTransient(500));
  TEST_ASSERT_TRUE(simStatusTransient(503));
  TEST_ASSERT_FALSE(simStatusTransient(200));
  TEST_ASSERT_FALSE(simStatusTransient(401));
  TEST_ASSERT_FALSE(simStatusTransient(404));
}

void test_already_active_asks_once_and_never_patches(void)
{
  SimAct a;
  simActBegin(&a, 1000);
  TEST_ASSERT_EQUAL(static_cast<int>(SimActRequest::Get), static_cast<int>(simActDue(&a, 1000)));
  simActAnswer(&a, 1500, 200, "{\"activated\":true}");
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::AlreadyActive), static_cast<int>(a.result));
  TEST_ASSERT_EQUAL(static_cast<int>(SimActRequest::None), static_cast<int>(simActDue(&a, 1600)));
  TEST_ASSERT_EQUAL_UINT8(1, a.requests);
  TEST_ASSERT_EQUAL_STRING("already active", a.detail);
}

void test_inactive_is_patched(void)
{
  SimAct a;
  simActBegin(&a, 0);
  simActDue(&a, 0);
  simActAnswer(&a, 400, 200, "{\"activated\":false}");
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::Running), static_cast<int>(a.result));
  TEST_ASSERT_EQUAL(static_cast<int>(SimActRequest::Patch), static_cast<int>(simActDue(&a, 400)));
  simActAnswer(&a, 900, 204, nullptr);
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::Activated), static_cast<int>(a.result));
  TEST_ASSERT_EQUAL_STRING("activated", a.detail);
}

void test_a_refused_get_is_an_error(void)
{
  SimAct a;
  simActBegin(&a, 0);
  simActDue(&a, 0);
  simActAnswer(&a, 300, 401, "{\"error\":\"unauthorized\"}");
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::Error), static_cast<int>(a.result));
  TEST_ASSERT_EQUAL_STRING("get 401", a.detail);
}

void test_a_get_without_the_field_is_an_error(void)
{
  SimAct a;
  simActBegin(&a, 0);
  simActDue(&a, 0);
  simActAnswer(&a, 300, 200, "<html>");
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::Error), static_cast<int>(a.result));
}

void test_a_refused_patch_is_an_error(void)
{
  SimAct a;
  simActBegin(&a, 0);
  simActDue(&a, 0);
  simActAnswer(&a, 300, 200, "{\"activated\":false}");
  simActDue(&a, 300);
  simActAnswer(&a, 600, 403, nullptr);
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::Error), static_cast<int>(a.result));
  TEST_ASSERT_EQUAL_STRING("patch 403", a.detail);
}

void test_no_answer_is_repeated_after_a_pause(void)
{
  SimAct a;
  simActBegin(&a, 0);
  simActDue(&a, 0);
  simActAnswer(&a, 10000, 0, nullptr);
  TEST_ASSERT_EQUAL(static_cast<int>(SimActRequest::None), static_cast<int>(simActDue(&a, 11000)));
  TEST_ASSERT_EQUAL(static_cast<int>(SimActRequest::Get), static_cast<int>(simActDue(&a, 11500)));
  simActAnswer(&a, 12000, 200, "{\"activated\":true}");
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::AlreadyActive), static_cast<int>(a.result));
  TEST_ASSERT_EQUAL_UINT8(2, a.requests);
}

void test_a_patch_that_gets_no_answer_is_repeated_as_a_patch(void)
{
  SimAct a;
  simActBegin(&a, 0);
  simActDue(&a, 0);
  simActAnswer(&a, 100, 200, "{\"activated\":false}");
  simActDue(&a, 100);
  simActAnswer(&a, 200, 503, nullptr);
  TEST_ASSERT_EQUAL(static_cast<int>(SimActRequest::Patch), static_cast<int>(simActDue(&a, 1800)));
  simActAnswer(&a, 1900, 200, "{}");
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::Activated), static_cast<int>(a.result));
}

void test_no_new_try_after_60_s(void)
{
  SimAct a;
  simActBegin(&a, 0);
  simActDue(&a, 0);
  simActAnswer(&a, 59000, 0, nullptr);
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::Running), static_cast<int>(a.result));
  simActDue(&a, 60500);
  simActAnswer(&a, 61000, 0, nullptr);
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::Unreachable), static_cast<int>(a.result));
  TEST_ASSERT_EQUAL_STRING("no answer", a.detail);

  simActBegin(&a, 0);
  simActDue(&a, 0);
  simActAnswer(&a, 61000, 502, nullptr);
  TEST_ASSERT_EQUAL(static_cast<int>(SimActResult::Unreachable), static_cast<int>(a.result));
  TEST_ASSERT_EQUAL_STRING("api 502", a.detail);
}

void test_the_clock_wrap(void)
{
  SimAct a;
  simActBegin(&a, 0xFFFFFF00u);
  simActDue(&a, 0xFFFFFF00u);
  simActAnswer(&a, 0xFFFFFFF0u, 0, nullptr);
  TEST_ASSERT_EQUAL(static_cast<int>(SimActRequest::None), static_cast<int>(simActDue(&a, 0x00000100u)));
  TEST_ASSERT_EQUAL(static_cast<int>(SimActRequest::Get), static_cast<int>(simActDue(&a, 0x00000600u)));
}

// After an activation the modem tries again at once instead of waiting.
void test_modem_retry_now_cuts_the_wait(void)
{
  ModemLink link;
  modemLinkInit(&link, 0);
  link.fails   = 4;
  link.wait_ms = 900000;
  modemLinkRetryNow(&link, 5000);
  TEST_ASSERT_EQUAL_UINT32(0, link.fails);
  TEST_ASSERT_EQUAL_UINT32(0, modemLinkRetryInMs(&link, 5000));
  ModemLinkIn in = {};
  in.now_ms      = 5000;
  TEST_ASSERT_EQUAL(static_cast<int>(ModemDo::PowerOn), static_cast<int>(modemLinkStep(&link, in).action));
}

void test_modem_retry_now_keeps_the_two_seconds_off(void)
{
  ModemLink link;
  modemLinkInit(&link, 0);
  link.wait_ms = 900000;
  modemLinkRetryNow(&link, 500); // VBAT went off 0.5 s ago
  ModemLinkIn in = {};
  in.now_ms      = 1000;
  TEST_ASSERT_EQUAL(static_cast<int>(ModemDo::Nothing), static_cast<int>(modemLinkStep(&link, in).action));
  in.now_ms = 2100;
  TEST_ASSERT_EQUAL(static_cast<int>(ModemDo::PowerOn), static_cast<int>(modemLinkStep(&link, in).action));
}

void test_modem_retry_now_leaves_a_live_modem_alone(void)
{
  ModemLink link;
  modemLinkInit(&link, 0);
  link.phase = ModemPhase::Network;
  link.fails = 2;
  modemLinkRetryNow(&link, 100);
  TEST_ASSERT_EQUAL(static_cast<int>(ModemPhase::Network), static_cast<int>(link.phase));
  TEST_ASSERT_EQUAL_UINT32(0, link.fails);
}

} // namespace

int main(int, char **)
{
  UNITY_BEGIN();
  RUN_TEST(test_iccid_from_the_modem_answer);
  RUN_TEST(test_only_onomondo_iccids);
  RUN_TEST(test_key_shape);
  RUN_TEST(test_parse_activated);
  RUN_TEST(test_transient_statuses);
  RUN_TEST(test_already_active_asks_once_and_never_patches);
  RUN_TEST(test_inactive_is_patched);
  RUN_TEST(test_a_refused_get_is_an_error);
  RUN_TEST(test_a_get_without_the_field_is_an_error);
  RUN_TEST(test_a_refused_patch_is_an_error);
  RUN_TEST(test_no_answer_is_repeated_after_a_pause);
  RUN_TEST(test_a_patch_that_gets_no_answer_is_repeated_as_a_patch);
  RUN_TEST(test_no_new_try_after_60_s);
  RUN_TEST(test_the_clock_wrap);
  RUN_TEST(test_modem_retry_now_cuts_the_wait);
  RUN_TEST(test_modem_retry_now_keeps_the_two_seconds_off);
  RUN_TEST(test_modem_retry_now_leaves_a_live_modem_alone);
  return UNITY_END();
}
