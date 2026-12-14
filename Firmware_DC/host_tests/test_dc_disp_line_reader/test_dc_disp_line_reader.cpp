// Lines of the motherBoard as the display receives them (stage D1 of the
// display, disp_line_reader of incunest_dc_display_logic).
#include <unity.h>

#include <cstring>
#include <string>
#include <vector>

#include "disp_line_reader.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

// Feeds a whole text and returns the lines handed on.
std::vector<std::string> feed(DispLineReader &r, const std::string &text)
{
  std::vector<std::string> out;
  for (char c : text) {
    if (r.push(c)) {
      TEST_ASSERT_EQUAL_size_t(strlen(r.line()), r.length());
      out.emplace_back(r.line());
    }
  }
  return out;
}

} // namespace

void test_lf_and_crlf(void)
{
  DispLineReader r;
  const auto lines = feed(r, "CTRL,TEL,30.1,-999.0,55,0\nCTRL,DUTY,10,0\r\nI (12) log text\r\n");
  TEST_ASSERT_EQUAL_size_t(3, lines.size());
  TEST_ASSERT_EQUAL_STRING("CTRL,TEL,30.1,-999.0,55,0", lines[0].c_str());
  TEST_ASSERT_EQUAL_STRING("CTRL,DUTY,10,0", lines[1].c_str());
  TEST_ASSERT_EQUAL_STRING("I (12) log text", lines[2].c_str());
  TEST_ASSERT_EQUAL_UINT32(3, r.lines());
  TEST_ASSERT_EQUAL_UINT32(0, r.too_long());
}

void test_empty_lines_are_skipped(void)
{
  DispLineReader r;
  const auto lines = feed(r, "\n\r\n\nA\n\r\n\n");
  TEST_ASSERT_EQUAL_size_t(1, lines.size());
  TEST_ASSERT_EQUAL_STRING("A", lines[0].c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.lines());
}

void test_only_the_last_cr_is_removed(void)
{
  DispLineReader r;
  const auto lines = feed(r, "a\rb\r\n");
  TEST_ASSERT_EQUAL_size_t(1, lines.size());
  TEST_ASSERT_EQUAL_STRING("a\rb", lines[0].c_str());
}

void test_line_of_exactly_kLineMax_is_kept(void)
{
  const std::string body(DispLineReader::kLineMax, 'x');
  {
    DispLineReader r;
    const auto lines = feed(r, body + "\n");
    TEST_ASSERT_EQUAL_size_t(1, lines.size());
    TEST_ASSERT_EQUAL_size_t(DispLineReader::kLineMax, lines[0].size());
  }
  {
    // With "\r\n" too: the '\r' must not make it too long.
    DispLineReader r;
    const auto lines = feed(r, body + "\r\n");
    TEST_ASSERT_EQUAL_size_t(1, lines.size());
    TEST_ASSERT_EQUAL_size_t(DispLineReader::kLineMax, lines[0].size());
    TEST_ASSERT_EQUAL_UINT32(0, r.too_long());
  }
}

void test_line_too_long_is_dropped_whole_and_the_next_is_read(void)
{
  DispLineReader r;
  const std::string longer(DispLineReader::kLineMax + 1, 'y');
  const auto lines = feed(r, longer + "\nCTRL,DUTY,1,2\n");
  TEST_ASSERT_EQUAL_size_t(1, lines.size());
  TEST_ASSERT_EQUAL_STRING("CTRL,DUTY,1,2", lines[0].c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r.lines());
  TEST_ASSERT_EQUAL_UINT32(1, r.too_long());

  // kLineMax characters and a '\r' that is not followed by '\n': too long.
  DispLineReader r2;
  const auto l2 = feed(r2, std::string(DispLineReader::kLineMax, 'z') + "\rq\r\nB\n");
  TEST_ASSERT_EQUAL_size_t(1, l2.size());
  TEST_ASSERT_EQUAL_STRING("B", l2[0].c_str());
  TEST_ASSERT_EQUAL_UINT32(1, r2.too_long());

  // A much longer line counts once.
  DispLineReader r3;
  feed(r3, std::string(5 * DispLineReader::kLineMax, 'w') + "\n");
  TEST_ASSERT_EQUAL_UINT32(1, r3.too_long());
  TEST_ASSERT_EQUAL_UINT32(0, r3.lines());
}

void test_line_valid_until_next_push(void)
{
  DispLineReader r;
  for (char c : std::string("AB")) {
    TEST_ASSERT_FALSE(r.push(c));
  }
  TEST_ASSERT_TRUE(r.push('\n'));
  TEST_ASSERT_EQUAL_STRING("AB", r.line());
  TEST_ASSERT_FALSE(r.push('C'));
  TEST_ASSERT_EQUAL_size_t(1, r.length());
  TEST_ASSERT_TRUE(r.push('\n'));
  TEST_ASSERT_EQUAL_STRING("C", r.line());
}

void test_reset_drops_the_half_line(void)
{
  DispLineReader r;
  feed(r, "CTRL,STATE,1,1,33.0");
  r.reset();
  // What follows the reset up to the next '\n' may be the middle of another
  // line: it is skipped, and not counted as too long.
  const auto lines = feed(r, "0,36.50,55\nCTRL,DUTY,3,4\n");
  TEST_ASSERT_EQUAL_size_t(1, lines.size());
  TEST_ASSERT_EQUAL_STRING("CTRL,DUTY,3,4", lines[0].c_str());
  TEST_ASSERT_EQUAL_UINT32(0, r.too_long());
  TEST_ASSERT_EQUAL_UINT32(1, r.lines());
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_lf_and_crlf);
  RUN_TEST(test_empty_lines_are_skipped);
  RUN_TEST(test_only_the_last_cr_is_removed);
  RUN_TEST(test_line_of_exactly_kLineMax_is_kept);
  RUN_TEST(test_line_too_long_is_dropped_whole_and_the_next_is_read);
  RUN_TEST(test_line_valid_until_next_push);
  RUN_TEST(test_reset_drops_the_half_line);
  return UNITY_END();
}
