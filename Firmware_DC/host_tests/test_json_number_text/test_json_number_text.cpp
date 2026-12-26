// The text of the numbers of the JSON the unit sends.
//
// The reference values below were produced by the ArduinoJson library (6.21.5)
// itself, the last time it was part of IncuNest-DC: the text of today has to
// be the same one, character by character, because it is what ThingsBoard has
// always received. Before the library was removed the two were also compared
// over 45 million floats, 20 million doubles and 200000 whole chunks of the
// wave, without one difference.
#include <unity.h>

#include <math.h>
#include <stdint.h>
#include <string.h>

#include "modules/util/json_number_text.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

struct FloatCase {
  uint32_t bits;
  const char *text;
};

struct DoubleCase {
  uint64_t bits;
  const char *text;
};

// A float by its bits, so that the value is exact whatever the compiler does
// with a decimal literal. The first ones are chosen (zero and minus zero, the
// two edges of the exponent form at 1e7 and 1e-5, the largest and smallest
// floats, not-a-number and the infinities); the rest are random bits and
// random values between -2 and 2, which is where the wave lives.
const FloatCase kFloats[] = {
    {0x00000000u, "0"}, {0x80000000u, "0"}, {0x3F800000u, "1"},
    {0xBF800000u, "-1"}, {0x3DCCCCCDu, "0.100000001"}, {0x3F000000u, "0.5"},
    {0x41200000u, "10"}, {0x4B189680u, "1e7"}, {0x4B18967Fu, "9999999"},
    {0x3727C5ACu, "9.999999747e-6"}, {0x3727C9F8u, "0.000010001"}, {0x3727C5A1u, "9.999989743e-6"},
    {0x7F7FFFFFu, "3.402823466e38"}, {0x00800000u, "1.175494351e-38"}, {0x00000001u, "1.401298464e-45"},
    {0x47F12065u, "123456.7891"}, {0x42C80000u, "100"}, {0x4F7FFFFFu, "4.29496704e9"},
    {0x4E6E6B28u, "1e9"}, {0x501502F9u, "1e10"}, {0x7FC00000u, "null"},
    {0x7F800000u, "null"}, {0xFF800000u, "null"}, {0xB74F204Au, "-0.000012346"},
    {0x42160000u, "37.5"}, {0x42C53333u, "98.59999847"}, {0x3900F990u, "0.000123"},
    {0x348637BDu, "2.499999994e-7"}, {0x4996B438u, "1234567"}, {0x4B3C614Eu, "1.2345678e7"},
    {0x1388F0AFu, "3.456855894e-27"}, {0x3A32E4C4u, "0.000682425"}, {0xC7A8C219u, "-86404.19531"},
    {0x51A829F6u, "9.028231168e10"}, {0x703B9643u, "2.322214084e29"}, {0xFA6CD0D3u, "-3.074043792e35"},
    {0xB9350397u, "-0.000172628"}, {0x74A13667u, "1.02180567e32"}, {0xFA5D855Cu, "-2.875506138e35"},
    {0x4ED9ECB9u, "1.828084864e9"}, {0x89DADD8Eu, "-5.268994001e-33"}, {0x438D0A17u, "282.0788269"},
    {0x80496E48u, "-6.743552678e-39"}, {0x1634D159u, "1.460634268e-25"}, {0x1271F16Eu, "7.634377633e-28"},
    {0x6B5BFA2Au, "2.659361209e26"}, {0x44B86ADAu, "1475.339111"}, {0x0412B388u, "1.724465423e-36"},
    {0x7FF84CA7u, "null"}, {0x871B97E6u, "-1.17055429e-34"}, {0xADE20444u, "-2.569511964e-11"},
    {0xDE69C5B0u, "-4.211265874e18"}, {0xCDC1D77Fu, "-4.0651568e8"}, {0x54B1E187u, "6.111943459e12"},
    {0x61855BACu, "3.075028271e20"}, {0x6497DE00u, "2.241164113e22"}, {0x10E1344Bu, "8.882742191e-29"},
    {0xACA0EB37u, "-4.573587602e-12"}, {0x49C3E8FAu, "1604895.25"}, {0xAC1CFC06u, "-2.230883447e-12"},
    {0xE8DB1F13u, "-8.278171823e24"}, {0xB1AC0DBCu, "-5.007420256e-9"}, {0x36A06C2Cu, "4.780964446e-6"},
    {0x5891AEBFu, "1.281437718e15"}, {0x73BE6545u, "3.016938456e31"}, {0xEDF58F38u, "-9.499621031e27"},
    {0xEE638498u, "-1.760334831e28"}, {0x4338B0B7u, "184.6902924"}, {0x065FCBB5u, "4.209129873e-35"},
    {0xC031FC70u, "-2.781032562"}, {0x99BD92FBu, "-1.960150691e-23"}, {0x4140BCBDu, "12.04607868"},
    {0xF33BAFC0u, "-1.487005838e31"}, {0xD9EE7122u, "-8.389429412e15"}, {0x3AF52138u, "0.001870192"},
    {0x2C8EB8C9u, "4.056398013e-12"}, {0x8C69D5CEu, "-1.801400659e-31"}, {0xCA6F7A26u, "-3923593.5"},
    {0xE8BCA304u, "-7.12649605e24"}, {0xF00879EEu, "-1.689494611e29"}, {0x22176489u, "2.051753887e-18"},
    {0x72E63F57u, "9.121040055e30"}, {0x85FE5DE3u, "-2.392053374e-35"}, {0x627864C3u, "1.145513294e21"},
    {0xC01ADC48u, "-2.419694901"}, {0x5B837F53u, "7.402643282e16"}, {0xAB4473B0u, "-6.979373676e-13"},
    {0x317FC101u, "3.721709385e-9"}, {0x77BEA6C0u, "7.733738242e33"}, {0x19B8A990u, "1.909363984e-23"},
    {0xBF971E05u, "-1.180603623"}, {0xBD8E3D10u, "-0.069452405"}, {0xBD174AA0u, "-0.036936402"},
    {0x3EE8DD60u, "0.454813957"}, {0xBF02AD96u, "-0.510461211"}, {0x3FE70A06u, "1.804993391"},
    {0xBDB92130u, "-0.090395331"}, {0xBF1ADF9Cu, "-0.604974508"}, {0xBF095408u, "-0.536438465"},
    {0xBF64D954u, "-0.893941164"}, {0x3FAD0396u, "1.351671934"}, {0xBE5B1CA0u, "-0.213976383"},
    {0x3F898C2Au, "1.074589968"}, {0x3FEA73ACu, "1.831655025"}, {0xBF3E782Eu, "-0.744021297"},
    {0xBFA40E80u, "-1.281692505"}, {0x3E94BC98u, "0.290501356"}, {0xBFB6EDF6u, "-1.429136992"},
    {0xBF655366u, "-0.895803809"}, {0xBFD53E6Du, "-1.665967584"}, {0xBE4127C8u, "-0.188628316"},
    {0x3E4179A0u, "0.188940525"}, {0xBF168CD6u, "-0.588086486"}, {0xBF425882u, "-0.759163022"},
    {0x3F212D54u, "0.629597902"}, {0xBF5E7EB8u, "-0.869121075"}, {0xBF04C2B0u, "-0.518595695"},
    {0x3FD78C78u, "1.683974266"}, {0xBE278E20u, "-0.163628101"}, {0xBE8883E8u, "-0.266631365"},
    {0x3F609680u, "0.877296448"}, {0xBEA6629Cu, "-0.32497108"}, {0xBEB23158u, "-0.348032713"},
    {0x3FF8F23Eu, "1.944892645"}, {0x3FD016B6u, "1.625693083"}, {0x3F964ECEu, "1.174279928"},
    {0xBFA39BD8u, "-1.278193474"}, {0xBF2074A0u, "-0.626779556"}, {0x3F76E7DCu, "0.964475393"},
    {0xBF4C73EAu, "-0.798643708"},
};

// Doubles around the places where the text changes shape: the carry of the
// rounding into the integer part, the same carry with an exponent, and the
// two thresholds. "10000000" (and not "1e7") for 9999999.9999 is what the
// library wrote: the carry came after the choice of the form.
const DoubleCase kDoubles[] = {
    {0x3FEFFFFFFFC90640ull, "1"}, {0x3FEFFFFFFFB9E7F8ull, "0.999999999"},
    {0x4023FFFFFFFC9064ull, "10"}, {0x4197D783FFD70A3Dull, "9.999999996e7"},
    {0x416312CFFFFF2E49ull, "10000000"}, {0x416312D000000000ull, "1e7"},
    {0x4197D783FFFBE76Dull, "1e8"}, {0x3EE4F8B588DFCE9Aull, "1e-5"},
    {0x3EE4F8B588E368F1ull, "1e-5"}, {0x3EE4F8B5893D7B5Full, "0.00001"},
    {0x7FEFFFFFFFFFFFFFull, "1.797693135e308"}, {0x0010000000000000ull, "2.225073859e-308"},
    {0x0000000000000001ull, "4.940656458e-324"}, {0x419D6F34547E6B75ull, "1.234567891e8"},
    {0x3FBF9ADD37C0A0CBull, "0.123456789"}, {0x4480F0CF064DD592ull, "1e22"},
    {0x44B52D02C7E14AF6ull, "1e23"}, {0x41EFFFFFFFE00000ull, "4.294967295e9"},
    {0x41F0000000000000ull, "4.294967296e9"}, {0x427A286ECDE00000ull, "1.79756e12"},
    {0x3FB999999999999Aull, "0.1"}, {0x3FD5555555555555ull, "0.333333333"},
    {0x3FE5555555555555ull, "0.666666667"}, {0xBE25798EE2308C3Aull, "-2.5e-9"},
    {0x54B249AD2594C37Dull, "1e100"}, {0x2B34FF632B6A83E4ull, "1.5e-100"},
    {0x412E847FFFFFF294ull, "1000000"},
};

} // namespace

void test_floats_are_written_as_the_library_wrote_them(void)
{
  for (const FloatCase &c : kFloats) {
    float f;
    memcpy(&f, &c.bits, sizeof(f));
    char text[32];
    const size_t n = jsonDoubleText(static_cast<double>(f), text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING(c.text, text);
    TEST_ASSERT_EQUAL_UINT(strlen(c.text), n);
  }
}

void test_doubles_are_written_as_the_library_wrote_them(void)
{
  for (const DoubleCase &c : kDoubles) {
    double d;
    memcpy(&d, &c.bits, sizeof(d));
    char text[32];
    const size_t n = jsonDoubleText(d, text, sizeof(text));
    TEST_ASSERT_EQUAL_STRING(c.text, text);
    TEST_ASSERT_EQUAL_UINT(strlen(c.text), n);
  }
}

void test_what_is_not_a_finite_number_is_null(void)
{
  char text[32];
  TEST_ASSERT_EQUAL_UINT(4, jsonDoubleText(NAN, text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("null", text);
  jsonDoubleText(INFINITY, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("null", text);
  jsonDoubleText(-INFINITY, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("null", text);
}

void test_minus_zero_keeps_no_sign(void)
{
  char text[32];
  jsonDoubleText(-0.0, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("0", text);
}

void test_a_text_that_does_not_fit_is_refused_whole(void)
{
  // "-1.797693135e308" takes 16 characters and its end.
  char text[32];
  memset(text, 'x', sizeof(text));
  TEST_ASSERT_EQUAL_UINT(0, jsonDoubleText(-1.7976931348623157e308, text, 16));
  TEST_ASSERT_EQUAL_STRING("", text);
  TEST_ASSERT_EQUAL_UINT(16, jsonDoubleText(-1.7976931348623157e308, text, 17));
  TEST_ASSERT_EQUAL_STRING("-1.797693135e308", text);
  TEST_ASSERT_EQUAL_UINT(0, jsonDoubleText(1.0, text, 1));
  TEST_ASSERT_EQUAL_UINT(0, jsonDoubleText(1.0, text, 0));
  TEST_ASSERT_EQUAL_UINT(0, jsonDoubleText(1.0, nullptr, 8));
}

void test_unsigned_integers(void)
{
  char text[32];
  TEST_ASSERT_EQUAL_UINT(1, jsonUnsignedText(0, text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("0", text);
  jsonUnsignedText(10, text, sizeof(text));
  TEST_ASSERT_EQUAL_STRING("10", text);
  // A time in milliseconds since 1970, which does not fit in 32 bits.
  TEST_ASSERT_EQUAL_UINT(13, jsonUnsignedText(1790199201020ull, text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("1790199201020", text);
  TEST_ASSERT_EQUAL_UINT(20, jsonUnsignedText(18446744073709551615ull, text, sizeof(text)));
  TEST_ASSERT_EQUAL_STRING("18446744073709551615", text);
  TEST_ASSERT_EQUAL_UINT(0, jsonUnsignedText(18446744073709551615ull, text, 20));
  TEST_ASSERT_EQUAL_STRING("", text);
  TEST_ASSERT_EQUAL_UINT(0, jsonUnsignedText(1, nullptr, 8));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_floats_are_written_as_the_library_wrote_them);
  RUN_TEST(test_doubles_are_written_as_the_library_wrote_them);
  RUN_TEST(test_what_is_not_a_finite_number_is_null);
  RUN_TEST(test_minus_zero_keeps_no_sign);
  RUN_TEST(test_a_text_that_does_not_fit_is_refused_whole);
  RUN_TEST(test_unsigned_integers);
  return UNITY_END();
}
