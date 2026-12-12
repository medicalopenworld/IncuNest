/*
 * Digital Butterworth low-pass filter of even order, written for IncuNest-DC
 * from the textbook design (it replaces the GPL-3.0 library the current
 * firmware uses, with the same response):
 *
 *   - analog Butterworth prototype, one second-order section per pair of
 *     conjugate poles: H_k(s) = wc^2 / (s^2 + 2 sin(theta_k) wc s + wc^2),
 *     theta_k = pi (2k + 1) / (2N), k = 0 .. N/2 - 1;
 *   - bilinear transform s = (1 - z^-1) / (1 + z^-1) with the cut-off
 *     pre-warped, wc = tan(pi fn / 2), so the -3 dB point of the digital
 *     filter is exactly fn;
 *   - fn is the cut-off relative to the Nyquist frequency: fn = fc / (fs / 2),
 *     0 < fn < 1 (the same convention as the current firmware, and as
 *     scipy.signal.butter);
 *   - coefficients and state in float, sections in direct form I, unity gain
 *     at DC.
 *
 * The filter is a state machine: call it once per sample, at the sample rate
 * fn was designed for. It starts from a zero state; prime() fills the state
 * as if the input had been constant for ever, so the first output equals the
 * first sample instead of rising from 0.
 */
#pragma once

#include <cmath>
#include <cstddef>

template <size_t N>
class ButterworthLowPass {
  static_assert(N >= 2 && N % 2 == 0, "even order only");
  static constexpr size_t kSections = N / 2;

public:
  struct Section {
    float b0, b1, b2; // numerator
    float a1, a2;     // denominator, a0 normalised to 1
  };

  explicit ButterworthLowPass(double fn)
  {
    const double kPi = 3.14159265358979323846;
    const double wc  = std::tan(kPi * fn / 2.0);
    const double wc2 = wc * wc;
    for (size_t k = 0; k < kSections; k++) {
      const double theta = kPi * static_cast<double>(2 * k + 1) / static_cast<double>(2 * N);
      const double d     = 2.0 * std::sin(theta) * wc; // 2 zeta wc
      const double a0    = 1.0 + d + wc2;
      Section &s = sections_[k];
      s.b0 = static_cast<float>(wc2 / a0);
      s.b1 = static_cast<float>(2.0 * wc2 / a0);
      s.b2 = static_cast<float>(wc2 / a0);
      s.a1 = static_cast<float>(2.0 * (wc2 - 1.0) / a0);
      s.a2 = static_cast<float>((1.0 - d + wc2) / a0);
    }
    reset();
  }

  // One sample in, one sample out.
  float operator()(float x)
  {
    for (size_t k = 0; k < kSections; k++) {
      State &st = state_[k];
      const Section &s = sections_[k];
      const float y = s.b0 * x + s.b1 * st.x1 + s.b2 * st.x2 - s.a1 * st.y1 - s.a2 * st.y2;
      st.x2 = st.x1;
      st.x1 = x;
      st.y2 = st.y1;
      st.y1 = y;
      x = y;
    }
    return x;
  }

  // Zero state, as after construction.
  void reset()
  {
    for (State &st : state_) {
      st = State{};
    }
  }

  // Steady state for a constant input `value`: every section has unity DC
  // gain, so all its past inputs and outputs equal `value`.
  void prime(float value)
  {
    for (State &st : state_) {
      st = State{value, value, value, value};
    }
  }

  const Section &section(size_t k) const { return sections_[k]; }
  static constexpr size_t sections() { return kSections; }

private:
  struct State {
    float x1, x2, y1, y2;
  };
  Section sections_[kSections];
  State state_[kSections];
};
