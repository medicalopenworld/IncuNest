// The reader of JSON text that took the place of the ArduinoJson library.
//
// What it has to do is small (find a member, walk an array, give a number, a
// boolean or a string), and what it must refuse is everything that is not
// JSON as RFC 8259 defines it. Before the library was removed the two read
// six million generated messages with the same result; the cases where they
// differ on purpose are in the last tests of this file.
#include <unity.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "modules/util/json_reader.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

bool valid(const char *text)
{
  JsonValue v;
  return jsonParse(text, &v);
}

JsonValue parsed(const char *text)
{
  JsonValue v;
  TEST_ASSERT_TRUE_MESSAGE(jsonParse(text, &v), text);
  return v;
}

} // namespace

void test_every_kind_of_value(void)
{
  TEST_ASSERT_TRUE(parsed("null").is(JsonKind::Null));
  TEST_ASSERT_TRUE(parsed("true").is(JsonKind::Bool));
  TEST_ASSERT_TRUE(parsed("false").is(JsonKind::Bool));
  TEST_ASSERT_TRUE(parsed("-12.5e3").is(JsonKind::Number));
  TEST_ASSERT_TRUE(parsed("\"a\"").is(JsonKind::String));
  TEST_ASSERT_TRUE(parsed("[]").is(JsonKind::Array));
  TEST_ASSERT_TRUE(parsed("{}").is(JsonKind::Object));
  // White space around the value, and only there, is part of the text.
  const JsonValue v = parsed(" \t\r\n {\"a\" : [ 1 , 2 ] } \n");
  TEST_ASSERT_TRUE(v.is(JsonKind::Object));
  TEST_ASSERT_EQUAL_CHAR('{', *v.begin);
  TEST_ASSERT_EQUAL_CHAR('}', *(v.end - 1));
}

void test_members_of_an_object(void)
{
  const JsonValue o = parsed("{\"a\":1,\"b\":{\"a\":2,\"c\":[3,{\"a\":4}]},\"d\":\"x\",\"e\":null}");
  double d = 0;
  TEST_ASSERT_TRUE(jsonNumber(jsonMember(o, "a"), &d));
  TEST_ASSERT_EQUAL_DOUBLE(1.0, d);
  // A key of an inner object is not a member of the outer one.
  TEST_ASSERT_FALSE(jsonMember(o, "c").exists());
  const JsonValue b = jsonMember(o, "b");
  TEST_ASSERT_TRUE(b.is(JsonKind::Object));
  TEST_ASSERT_TRUE(jsonNumber(jsonMember(b, "a"), &d));
  TEST_ASSERT_EQUAL_DOUBLE(2.0, d);
  TEST_ASSERT_TRUE(jsonMember(b, "c").is(JsonKind::Array));
  TEST_ASSERT_TRUE(jsonStringEquals(jsonMember(o, "d"), "x"));
  // A null is a member that exists; a key that is not there is not.
  TEST_ASSERT_TRUE(jsonMember(o, "e").exists());
  TEST_ASSERT_TRUE(jsonMember(o, "e").is(JsonKind::Null));
  TEST_ASSERT_FALSE(jsonMember(o, "f").exists());
  TEST_ASSERT_FALSE(jsonMember(o, "").exists());
  TEST_ASSERT_FALSE(jsonMember(o, nullptr).exists());
}

void test_a_member_of_what_is_not_an_object_does_not_exist(void)
{
  TEST_ASSERT_FALSE(jsonMember(parsed("[1]"), "a").exists());
  TEST_ASSERT_FALSE(jsonMember(parsed("\"a\""), "a").exists());
  TEST_ASSERT_FALSE(jsonMember(JsonValue{}, "a").exists());
  // And so on down: a member of a member that is not there.
  const JsonValue o = parsed("{\"shared\":5}");
  TEST_ASSERT_FALSE(jsonMember(jsonMember(o, "shared"), "a").exists());
  TEST_ASSERT_FALSE(jsonMember(jsonMember(o, "absent"), "a").exists());
}

void test_a_key_written_with_escapes_is_the_same_key(void)
{
  const JsonValue o = parsed("{\"family_qr_ur\\u006c\":1,\"a\\/b\":2,\"\":3}");
  TEST_ASSERT_TRUE(jsonMember(o, "family_qr_url").exists());
  TEST_ASSERT_TRUE(jsonMember(o, "a/b").exists());
  TEST_ASSERT_TRUE(jsonMember(o, "").exists());
  // A key that only starts like the one asked for is another key.
  TEST_ASSERT_FALSE(jsonMember(o, "family_qr_ur").exists());
  TEST_ASSERT_FALSE(jsonMember(o, "family_qr_url2").exists());
}

void test_with_a_repeated_key_the_last_one_counts(void)
{
  double d = 0;
  TEST_ASSERT_TRUE(jsonNumber(jsonMember(parsed("{\"a\":1,\"b\":0,\"a\":2}"), "a"), &d));
  TEST_ASSERT_EQUAL_DOUBLE(2.0, d);
  // Also when the last one is null. (The library that this replaced kept
  // the earlier value there: it skipped a null without storing it.)
  TEST_ASSERT_TRUE(jsonMember(parsed("{\"a\":1,\"a\":null}"), "a").is(JsonKind::Null));
}

void test_elements_of_an_array(void)
{
  const JsonValue a = parsed("[ 1 , \"two\" , [3,4] , {\"five\":5} , null ]");
  JsonValue e       = jsonFirst(a);
  TEST_ASSERT_TRUE(e.is(JsonKind::Number));
  e = jsonNext(a, e);
  TEST_ASSERT_TRUE(jsonStringEquals(e, "two"));
  e = jsonNext(a, e);
  TEST_ASSERT_TRUE(e.is(JsonKind::Array));
  const JsonValue inner = e;
  e                     = jsonNext(a, e);
  TEST_ASSERT_TRUE(e.is(JsonKind::Object));
  e = jsonNext(a, e);
  TEST_ASSERT_TRUE(e.is(JsonKind::Null));
  e = jsonNext(a, e);
  TEST_ASSERT_FALSE(e.exists());
  // After the end, the end; and the inner array has its own two elements.
  TEST_ASSERT_FALSE(jsonNext(a, e).exists());
  int n = 0;
  for (JsonValue v = jsonFirst(inner); v.exists(); v = jsonNext(inner, v)) {
    n++;
  }
  TEST_ASSERT_EQUAL_INT(2, n);
  TEST_ASSERT_FALSE(jsonFirst(parsed("[]")).exists());
  TEST_ASSERT_FALSE(jsonFirst(parsed("[ ]")).exists());
  TEST_ASSERT_FALSE(jsonFirst(parsed("{}")).exists());
  // An element of another array is not walked on from.
  TEST_ASSERT_FALSE(jsonNext(inner, jsonFirst(a)).exists());
}

void test_numbers(void)
{
  struct {
    const char *text;
    double value;
  } const cases[] = {
      {"0", 0.0},          {"7", 7.0},         {"-7", -7.0},     {"1.5", 1.5},       {"1e3", 1000.0},
      {"1E+2", 100.0},     {"2.5e-3", 0.0025}, {"0.000001", 1e-6}, {"1797560000000", 1797560000000.0},
      {"18446744073709551615", 18446744073709551615.0}, {"1797560000000.75", 1797560000000.75},
  };
  for (const auto &c : cases) {
    double d = -1;
    TEST_ASSERT_TRUE_MESSAGE(jsonNumber(parsed(c.text), &d), c.text);
    TEST_ASSERT_EQUAL_DOUBLE_MESSAGE(c.value, d, c.text);
  }
  // Exact to the last bit, not only within a margin: the nearest double of
  // each text. 2^53 + 1 has none of its own and goes to the even neighbour;
  // 2^64 is the number the library read ten times too large.
  struct {
    const char *text;
    uint64_t bits;
  } const exact[] = {
      {"0.1", 0x3FB999999999999AULL},
      {"9007199254740993", 0x4340000000000000ULL},
      {"18446744073709551616", 0x43F0000000000000ULL},
      {"1797560000000", 0x427A286ECDE00000ULL},
      {"-0", 0x8000000000000000ULL},
      {"-0.0", 0x8000000000000000ULL},
  };
  for (const auto &c : exact) {
    double x = 1;
    TEST_ASSERT_TRUE_MESSAGE(jsonNumber(parsed(c.text), &x), c.text);
    uint64_t bits = 0;
    memcpy(&bits, &x, sizeof(bits));
    TEST_ASSERT_EQUAL_HEX64_MESSAGE(c.bits, bits, c.text);
  }
  // Too large for a double: an infinity, for the range check of the caller.
  double d = 0;
  TEST_ASSERT_TRUE(jsonNumber(parsed("1e999"), &d));
  TEST_ASSERT_TRUE(isinf(d) && d > 0);
  TEST_ASSERT_TRUE(jsonNumber(parsed("1e-999"), &d));
  TEST_ASSERT_EQUAL_DOUBLE(0.0, d);
  // The number ends where its text ends, whatever comes after it.
  const JsonValue a = parsed("[12,345]");
  TEST_ASSERT_TRUE(jsonNumber(jsonFirst(a), &d));
  TEST_ASSERT_EQUAL_DOUBLE(12.0, d);
}

void test_a_number_is_only_a_number(void)
{
  double d = 5;
  bool b   = true;
  TEST_ASSERT_FALSE(jsonNumber(parsed("\"38\""), &d));
  TEST_ASSERT_FALSE(jsonNumber(parsed("true"), &d));
  TEST_ASSERT_FALSE(jsonNumber(parsed("null"), &d));
  TEST_ASSERT_FALSE(jsonNumber(parsed("[1]"), &d));
  TEST_ASSERT_FALSE(jsonNumber(JsonValue{}, &d));
  TEST_ASSERT_EQUAL_DOUBLE(5.0, d);
  TEST_ASSERT_FALSE(jsonBool(parsed("1"), &b));
  TEST_ASSERT_FALSE(jsonBool(parsed("\"true\""), &b));
  TEST_ASSERT_TRUE(b);
  TEST_ASSERT_TRUE(jsonBool(parsed("false"), &b));
  TEST_ASSERT_FALSE(b);
  TEST_ASSERT_TRUE(jsonBool(parsed("true"), &b));
  TEST_ASSERT_TRUE(b);
}

void test_strings_and_their_escapes(void)
{
  char out[64];
  TEST_ASSERT_TRUE(jsonString(parsed("\"https:\\/\\/x.org\\/f\""), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("https://x.org/f", out);
  TEST_ASSERT_TRUE(jsonString(parsed("\"\\\"\\\\\\b\\f\\n\\r\\t\""), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("\"\\\b\f\n\r\t", out);
  TEST_ASSERT_TRUE(jsonString(parsed("\"\""), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  // \u in one, two and three bytes of UTF-8, and a pair for four.
  TEST_ASSERT_TRUE(jsonString(parsed("\"\\u0041\\u00e9\\u20AC\\ud83d\\ude00\""), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("A\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80", out);
  // UTF-8 written as it is passes untouched.
  TEST_ASSERT_TRUE(jsonString(parsed("\"caf\xC3\xA9\""), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("caf\xC3\xA9", out);
  TEST_ASSERT_TRUE(jsonStringEquals(parsed("\"caf\\u00e9\""), "caf\xC3\xA9"));
  TEST_ASSERT_FALSE(jsonStringEquals(parsed("\"cafe\""), "caf"));
  TEST_ASSERT_FALSE(jsonStringEquals(parsed("\"caf\""), "cafe"));
  TEST_ASSERT_FALSE(jsonStringEquals(parsed("5"), "5"));
  TEST_ASSERT_FALSE(jsonStringEquals(parsed("\"a\""), nullptr));
  // An escaped NUL ends the C string there.
  TEST_ASSERT_TRUE(jsonString(parsed("\"ab\\u0000cd\""), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("ab", out);
  TEST_ASSERT_TRUE(jsonStringEquals(parsed("\"ab\\u0000cd\""), "ab"));
}

void test_a_string_that_does_not_fit_is_refused_whole(void)
{
  char out[4];
  memset(out, 'x', sizeof(out));
  TEST_ASSERT_TRUE(jsonString(parsed("\"abc\""), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("abc", out);
  TEST_ASSERT_FALSE(jsonString(parsed("\"abcd\""), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  // Never half a character: three bytes of a euro sign do not leave two.
  TEST_ASSERT_FALSE(jsonString(parsed("\"ab\\u20ac\""), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  // And what is not a string leaves an empty text.
  memset(out, 'x', sizeof(out));
  TEST_ASSERT_FALSE(jsonString(parsed("5"), out, sizeof(out)));
  TEST_ASSERT_EQUAL_STRING("", out);
  TEST_ASSERT_FALSE(jsonString(parsed("\"a\""), out, 0));
  TEST_ASSERT_FALSE(jsonString(parsed("\"a\""), nullptr, 4));
}

void test_what_is_not_json_is_refused(void)
{
  const char *const bad[] = {
      "",           "   ",        "nul",          "tru",         "falsee",       "True",
      "{",          "}",          "[",            "]",           "[1,2",         "[1,]",
      "[,1]",       "[1 2]",      "{\"a\"}",      "{\"a\":}",    "{\"a\":1,}",   "{,\"a\":1}",
      "{\"a\":1 \"b\":2}",        "{\"a\" 1}",    "{1:2}",       "\"abc",        "\"a\\x\"",
      "\"a\\u12\"", "\"a\\u12G4\"",               "\"\\ud83d\"", "\"\\ud83dx\"", "\"\\ud83d\\u0041\"",
      "\"\\ude00\"",              "\"a\tb\"",     "\"a\nb\"",    "+1",           ".5",
      "5.",         "05",         "-",            "-a",          "1e",           "1e+",
      "1.e3",       "0x10",       "NaN",          "Infinity",    "-Infinity",    "1 2",
      "{}{}",       "{} x",       "[1]//c",       "/*c*/1",      "{a:1}",        "{'a':1}",
      "'a'",        "\"a\" \"b\"", "null,",
  };
  for (const char *text : bad) {
    JsonValue v;
    v.kind = JsonKind::Number;
    TEST_ASSERT_FALSE_MESSAGE(jsonParse(text, &v), text);
    TEST_ASSERT_FALSE_MESSAGE(v.exists(), text);
  }
  JsonValue v;
  TEST_ASSERT_FALSE(jsonParse(nullptr, &v));
  TEST_ASSERT_FALSE(jsonParse("1", nullptr));
}

void test_ten_levels_of_nesting_and_no_more(void)
{
  TEST_ASSERT_TRUE(valid("[[[[[[[[[[1]]]]]]]]]]"));
  TEST_ASSERT_FALSE(valid("[[[[[[[[[[[1]]]]]]]]]]]"));
  TEST_ASSERT_TRUE(valid("{\"a\":[{\"a\":[{\"a\":[{\"a\":[{\"a\":[1]}]}]}]}]}"));
  TEST_ASSERT_FALSE(valid("[{\"a\":[{\"a\":[{\"a\":[{\"a\":[{\"a\":[1]}]}]}]}]}]"));
  // A text of nothing but opening brackets does not take the stack with it.
  char deep[2001];
  memset(deep, '[', sizeof(deep) - 1);
  deep[sizeof(deep) - 1] = '\0';
  TEST_ASSERT_FALSE(valid(deep));
}

void test_a_long_text_is_read_whole(void)
{
  // The library read into a pool of 768 bytes and refused, as a whole, a
  // message that did not fit. There is no such size here.
  static char text[6000];
  size_t n = 0;
  n += static_cast<size_t>(snprintf(text + n, sizeof(text) - n, "{"));
  for (int i = 0; i < 200; i++) {
    n += static_cast<size_t>(snprintf(text + n, sizeof(text) - n, "\"key_number_%d\":%d,", i, i));
  }
  n += static_cast<size_t>(snprintf(text + n, sizeof(text) - n, "\"last\":\"here\"}"));
  TEST_ASSERT_TRUE(n < sizeof(text));
  const JsonValue o = parsed(text);
  double d          = 0;
  TEST_ASSERT_TRUE(jsonNumber(jsonMember(o, "key_number_199"), &d));
  TEST_ASSERT_EQUAL_DOUBLE(199.0, d);
  TEST_ASSERT_TRUE(jsonStringEquals(jsonMember(o, "last"), "here"));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_every_kind_of_value);
  RUN_TEST(test_members_of_an_object);
  RUN_TEST(test_a_member_of_what_is_not_an_object_does_not_exist);
  RUN_TEST(test_a_key_written_with_escapes_is_the_same_key);
  RUN_TEST(test_with_a_repeated_key_the_last_one_counts);
  RUN_TEST(test_elements_of_an_array);
  RUN_TEST(test_numbers);
  RUN_TEST(test_a_number_is_only_a_number);
  RUN_TEST(test_strings_and_their_escapes);
  RUN_TEST(test_a_string_that_does_not_fit_is_refused_whole);
  RUN_TEST(test_what_is_not_json_is_refused);
  RUN_TEST(test_ten_levels_of_nesting_and_no_more);
  RUN_TEST(test_a_long_text_is_read_whole);
  return UNITY_END();
}
