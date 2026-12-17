// Own Butterworth filter of IncuNest-DC against SciPy (butterworth_reference.h,
// regenerated with gen_reference.py) and against its defining properties.
#include <cmath>
#include <complex>
#include <unity.h>

#include "butterworth.h"
#include "butterworth_reference.h"

void setUp(void) {}
void tearDown(void) {}

namespace {

// |H(e^jw)| of the cascade, w in radians per sample.
double magnitude(const ButterworthLowPass<6> &f, double w)
{
  const std::complex<double> z1 = std::polar(1.0, -w); // z^-1
  const std::complex<double> z2 = z1 * z1;
  std::complex<double> h(1.0, 0.0);
  for (size_t k = 0; k < f.sections(); k++) {
    const auto &s = f.section(k);
    h *= (double(s.b0) + double(s.b1) * z1 + double(s.b2) * z2) /
         (1.0 + double(s.a1) * z1 + double(s.a2) * z2);
  }
  return std::abs(h);
}

// The denominators (the poles) must be SciPy's, in any order.
void checkPoles(const ButterworthLowPass<6> &f, const double (*sos)[6])
{
  for (int r = 0; r < 3; r++) {
    bool found = false;
    for (size_t k = 0; k < f.sections(); k++) {
      if (std::fabs(f.section(k).a1 - sos[r][4]) < 1e-6 &&
          std::fabs(f.section(k).a2 - sos[r][5]) < 1e-6) {
        found = true;
      }
    }
    TEST_ASSERT_TRUE_MESSAGE(found, "a section of SciPy has no match");
  }
}

void checkOutput(double fn, const double *ref)
{
  ButterworthLowPass<6> f(fn);
  double worst = 0.0;
  for (int i = 0; i < kRefSamples; i++) {
    const double y = f(static_cast<float>(kRefInput[i]));
    worst = std::fmax(worst, std::fabs(y - ref[i]));
  }
  // Float state against a double reference, on signals up to ~57: within
  // 1 mK, far below the 0.01 degC resolution shown anywhere.
  TEST_ASSERT_LESS_THAN_DOUBLE(1e-3, worst);
}

} // namespace

void test_poles_match_scipy(void)
{
  checkPoles(ButterworthLowPass<6>(0.02), kRefSos_fan);
  checkPoles(ButterworthLowPass<6>(0.2), kRefSos_skin);
}

void test_output_matches_scipy_fan(void) { checkOutput(0.02, kRefOutput_fan); }
void test_output_matches_scipy_skin(void) { checkOutput(0.2, kRefOutput_skin); }

void test_unity_gain_and_minus_3db_at_cutoff(void)
{
  const double kPi = 3.14159265358979323846;
  for (double fn : {0.02, 0.2}) {
    ButterworthLowPass<6> f(fn);
    // Float coefficients: the DC gain is 1 within 2e-5 (0.02 us on a 1 ms
    // tachometer period).
    TEST_ASSERT_DOUBLE_WITHIN(1e-4, 1.0, magnitude(f, 0.0));
    TEST_ASSERT_DOUBLE_WITHIN(1e-4, 1.0 / std::sqrt(2.0), magnitude(f, kPi * fn));
    // Sixth order: -36 dB per octave well above the cut-off.
    TEST_ASSERT_LESS_THAN_DOUBLE(0.02, magnitude(f, kPi * fn * 2.0));
  }
}

void test_constant_input_settles_on_the_input(void)
{
  ButterworthLowPass<6> f(0.2);
  float y = 0.0f;
  for (int i = 0; i < 200; i++) {
    y = f(36.5f);
  }
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 36.5f, y);
}

// prime() is what the current firmware gets by feeding the first sample 200
// times: the first output is the sample itself, not a ramp from 0.
void test_prime_starts_on_the_value(void)
{
  ButterworthLowPass<6> primed(0.2);
  ButterworthLowPass<6> fed(0.2);
  primed.prime(34.2f);
  for (int i = 0; i < 200; i++) {
    fed(34.2f);
  }
  TEST_ASSERT_FLOAT_WITHIN(1e-4f, 34.2f, primed(34.2f));
  // (Unity's macros may evaluate their arguments more than once: the filters
  // are called outside them.)
  for (float x : {34.3f, 34.5f, 33.9f, 34.0f}) {
    const float expected = fed(x);
    const float actual   = primed(x);
    TEST_ASSERT_FLOAT_WITHIN(1e-4f, expected, actual);
  }
}

void test_reset_forgets_the_past(void)
{
  ButterworthLowPass<6> a(0.02);
  ButterworthLowPass<6> b(0.02);
  for (int i = 0; i < 50; i++) {
    a(5000.0f);
  }
  a.reset();
  for (float x : {1000.0f, 1010.0f, 990.0f}) {
    const float expected = b(x);
    const float actual   = a(x);
    TEST_ASSERT_EQUAL_FLOAT(expected, actual);
  }
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_poles_match_scipy);
  RUN_TEST(test_output_matches_scipy_fan);
  RUN_TEST(test_output_matches_scipy_skin);
  RUN_TEST(test_unity_gain_and_minus_3db_at_cutoff);
  RUN_TEST(test_constant_input_settles_on_the_input);
  RUN_TEST(test_prime_starts_on_the_value);
  RUN_TEST(test_reset_forgets_the_past);
  return UNITY_END();
}
