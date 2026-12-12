// PidV1 (pid_v1.h): the regulator of IncuNest-DC must give, number by number,
// what Arduino-PID-Library 1.2.1 gives in the current firmware.
#include <unity.h>

#include "pid_v1.h"

namespace {

// Reference: the arithmetic of PID_v1.cpp 1.2.1 (Brett Beauregard, MIT
// licence), kept in its original shape (pointers, global clock) so that the
// comparison below is against the library as the current firmware uses it.
uint32_t ref_millis = 0;

class RefPid {
 public:
  RefPid(double *in, double *out, double *sp, double Kp, double Ki, double Kd, bool pOnE_,
         bool reverse)
      : myInput(in), myOutput(out), mySetpoint(sp)
  {
    inAuto = false;
    SetOutputLimits(0, 255);
    SampleTime = 100;
    controllerDirectionReverse = reverse;
    SetTunings(Kp, Ki, Kd, pOnE_);
    lastTime = ref_millis - SampleTime;
  }
  bool Compute()
  {
    if (!inAuto) return false;
    unsigned long now        = ref_millis;
    unsigned long timeChange = static_cast<uint32_t>(now - lastTime);
    if (timeChange >= SampleTime) {
      double input  = *myInput;
      double error  = *mySetpoint - input;
      double dInput = (input - lastInput);
      outputSum += (ki * error);
      if (!pOnE) outputSum -= kp * dInput;
      if (outputSum > outMax) outputSum = outMax;
      else if (outputSum < outMin) outputSum = outMin;
      double output;
      if (pOnE) output = kp * error;
      else output = 0;
      output += outputSum - kd * dInput;
      if (output > outMax) output = outMax;
      else if (output < outMin) output = outMin;
      *myOutput = output;
      lastInput = input;
      lastTime  = static_cast<uint32_t>(now);
      return true;
    }
    return false;
  }
  void SetTunings(double Kp, double Ki, double Kd, bool pOnE_)
  {
    if (Kp < 0 || Ki < 0 || Kd < 0) return;
    pOnE                   = pOnE_;
    double SampleTimeInSec = static_cast<double>(SampleTime) / 1000;
    kp = Kp;
    ki = Ki * SampleTimeInSec;
    kd = Kd / SampleTimeInSec;
    if (controllerDirectionReverse) {
      kp = (0 - kp);
      ki = (0 - ki);
      kd = (0 - kd);
    }
  }
  void SetSampleTime(int NewSampleTime)
  {
    if (NewSampleTime > 0) {
      double ratio = static_cast<double>(NewSampleTime) / static_cast<double>(SampleTime);
      ki *= ratio;
      kd /= ratio;
      SampleTime = static_cast<unsigned long>(NewSampleTime);
    }
  }
  void SetOutputLimits(double Min, double Max)
  {
    if (Min >= Max) return;
    outMin = Min;
    outMax = Max;
    if (inAuto) {
      if (*myOutput > outMax) *myOutput = outMax;
      else if (*myOutput < outMin) *myOutput = outMin;
      if (outputSum > outMax) outputSum = outMax;
      else if (outputSum < outMin) outputSum = outMin;
    }
  }
  void SetMode(bool automatic)
  {
    if (automatic && !inAuto) {
      outputSum = *myOutput;
      lastInput = *myInput;
      if (outputSum > outMax) outputSum = outMax;
      else if (outputSum < outMin) outputSum = outMin;
    }
    inAuto = automatic;
  }

 private:
  double kp = 0, ki = 0, kd = 0;
  bool controllerDirectionReverse = false;
  bool pOnE                       = true;
  double *myInput, *myOutput, *mySetpoint;
  uint32_t lastTime = 0;
  double outputSum = 0, lastInput = 0;
  unsigned long SampleTime = 100;
  double outMin = 0, outMax = 0;
  bool inAuto = false;
};

// Small deterministic generator: the same sequence on every machine.
uint32_t rng_state = 1;
uint32_t rng(void)
{
  rng_state = rng_state * 1664525u + 1013904223u;
  return rng_state >> 8;
}
double rngBetween(double lo, double hi) { return lo + (hi - lo) * (rng() % 10000u) / 10000.0; }

using P = PidV1::Proportional;
using D = PidV1::Direction;

} // namespace

void setUp(void)
{
  ref_millis = 0;
  rng_state  = 1;
}
void tearDown(void) {}

void test_manual_computes_nothing(void)
{
  PidV1 pid(2.0, 0.5, 1.0, P::OnError, D::Direct);
  pid.setOutput(42.0);
  TEST_ASSERT_FALSE(pid.automatic());
  TEST_ASSERT_FALSE(pid.compute(10.0, 30.0, 1000));
  TEST_ASSERT_EQUAL_DOUBLE(42.0, pid.output());
}

void test_one_step_by_hand(void)
{
  // Sample time 100 ms: ki = 0.5 * 0.1 = 0.05 and kd = 1 / 0.1 = 10 per sample.
  PidV1 pid(2.0, 0.5, 1.0, P::OnError, D::Direct);
  pid.setOutput(10.0);
  pid.setAutomatic(true, 20.0);
  TEST_ASSERT_TRUE(pid.compute(22.0, 30.0, 100));
  // error 8, input rose 2: integral 10 + 0.05*8 = 10.4; output 2*8 + 10.4 - 10*2.
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, 10.4, pid.outputSum());
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, 6.4, pid.output());
}

void test_first_step_is_due_at_once_then_every_sample(void)
{
  PidV1 pid(1.0, 0.0, 0.0, P::OnError, D::Direct); // built at time 0
  pid.setSampleTime(200);
  pid.setAutomatic(true, 0.0);
  TEST_ASSERT_TRUE(pid.compute(0.0, 1.0, 6000));
  TEST_ASSERT_FALSE(pid.compute(0.0, 1.0, 6001));
  TEST_ASSERT_FALSE(pid.compute(0.0, 1.0, 6199));
  TEST_ASSERT_TRUE(pid.compute(0.0, 1.0, 6200));
}

void test_manual_to_automatic_without_a_jump(void)
{
  PidV1 pid(0.03, 0.05, 0.0, P::OnError, D::Direct);
  pid.setOutputLimits(100.0, 255.0);
  pid.setSampleTime(200);
  pid.setOutput(130.0);
  pid.setAutomatic(true, 4000.0);
  TEST_ASSERT_TRUE(pid.compute(4000.0, 4000.0, 6000)); // on target: nothing to correct
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, 130.0, pid.output());
}

void test_seed_outside_the_limits_is_brought_inside(void)
{
  PidV1 pid(0.0, 1.0, 0.0, P::OnError, D::Direct);
  pid.setOutputLimits(100.0, 255.0);
  pid.setOutput(20.0);
  pid.setAutomatic(true, 0.0);
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, 100.0, pid.outputSum());
}

void test_fan_loop_numbers(void)
{
  // The fan loop of the current firmware: KP 0.03, KI 0.05, 200 ms, 100..255.
  PidV1 pid(0.03, 0.05, 0.0, P::OnError, D::Direct);
  pid.setOutputLimits(100.0, 255.0);
  pid.setSampleTime(200);
  pid.setOutput(130.0);
  pid.setAutomatic(true, 3500.0);
  TEST_ASSERT_TRUE(pid.compute(3500.0, 4000.0, 6000));
  // error 500: integral 130 + 0.05*0.2*500 = 135; output 0.03*500 + 135.
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 135.0, pid.outputSum());
  TEST_ASSERT_DOUBLE_WITHIN(1e-9, 150.0, pid.output());
}

void test_integral_does_not_wind_up(void)
{
  PidV1 pid(0.0, 10.0, 0.0, P::OnError, D::Direct);
  pid.setAutomatic(true, 0.0);
  uint32_t t = 0;
  for (int i = 0; i < 1000; ++i) { // far more than needed to saturate
    t += 100;
    pid.compute(0.0, 100.0, t);
  }
  TEST_ASSERT_EQUAL_DOUBLE(255.0, pid.output());
  TEST_ASSERT_EQUAL_DOUBLE(255.0, pid.outputSum());
  // The error changes sign: the output leaves the limit in the very next step.
  t += 100;
  pid.compute(200.0, 100.0, t);
  TEST_ASSERT_TRUE(pid.output() < 255.0);
}

void test_sample_time_rescales_the_gains(void)
{
  PidV1 pid(0.0, 1.0, 0.0, P::OnError, D::Direct); // ki = 0.1 per 100 ms sample
  pid.setSampleTime(200);                           // 0.2 per 200 ms sample
  pid.setAutomatic(true, 0.0);
  pid.compute(0.0, 10.0, 200);
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, 2.0, pid.output());
  pid.setSampleTime(0); // ignored
  TEST_ASSERT_EQUAL_UINT32(200, pid.sampleTimeMs());
}

void test_reverse_direction(void)
{
  PidV1 pid(2.0, 0.0, 0.0, P::OnError, D::Reverse);
  pid.setOutputLimits(-100.0, 100.0);
  pid.setAutomatic(true, 0.0);
  pid.compute(0.0, 10.0, 100);
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, -20.0, pid.output());
}

void test_proportional_on_measurement(void)
{
  PidV1 pid(2.0, 0.0, 0.0, P::OnMeasurement, D::Direct);
  pid.setOutput(50.0);
  pid.setAutomatic(true, 10.0);
  pid.compute(13.0, 100.0, 100); // the input rose 3: the output drops 2*3
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, 44.0, pid.output());
}

void test_limits_in_automatic_clamp_at_once(void)
{
  PidV1 pid(0.0, 1.0, 0.0, P::OnError, D::Direct);
  pid.setOutput(200.0);
  pid.setAutomatic(true, 0.0);
  pid.setOutputLimits(0.0, 150.0);
  TEST_ASSERT_EQUAL_DOUBLE(150.0, pid.output());
  TEST_ASSERT_EQUAL_DOUBLE(150.0, pid.outputSum());
  pid.setOutputLimits(10.0, 10.0); // min >= max: ignored
  pid.setOutputLimits(20.0, 10.0);
  pid.compute(0.0, 1000.0, 100);
  TEST_ASSERT_EQUAL_DOUBLE(150.0, pid.output());
}

void test_negative_gains_are_ignored(void)
{
  PidV1 pid(1.0, 0.0, 0.0, P::OnError, D::Direct);
  pid.setTunings(-1.0, 0.0, 0.0);
  pid.setAutomatic(true, 0.0);
  pid.compute(0.0, 10.0, 100);
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, 10.0, pid.output());
}

void test_clock_wrap(void)
{
  PidV1 pid(1.0, 0.0, 0.0, P::OnError, D::Direct, 0xFFFFFF00u);
  pid.setAutomatic(true, 0.0);
  TEST_ASSERT_TRUE(pid.compute(0.0, 1.0, 0xFFFFFFC0u));
  TEST_ASSERT_FALSE(pid.compute(0.0, 1.0, 0xFFFFFFF0u)); // 48 ms later
  TEST_ASSERT_TRUE(pid.compute(0.0, 2.0, 0x00000030u));  // 112 ms later, past the wrap
  TEST_ASSERT_DOUBLE_WITHIN(1e-12, 2.0, pid.output());
}

// The same sequence of calls to PidV1 and to the library: every output must be
// the same double, bit for bit.
void run_against_reference(double kp, double ki, double kd, bool p_on_error, bool reverse)
{
  double in = 0.0, out = 0.0, sp = 0.0;
  ref_millis = 0;
  RefPid ref(&in, &out, &sp, kp, ki, kd, p_on_error, reverse);
  PidV1 pid(kp, ki, kd, p_on_error ? P::OnError : P::OnMeasurement,
            reverse ? D::Reverse : D::Direct, 0);

  ref.SetOutputLimits(100.0, 255.0);
  pid.setOutputLimits(100.0, 255.0);
  ref.SetSampleTime(200);
  pid.setSampleTime(200);

  bool automatic = false;
  int computed   = 0;
  for (int step = 0; step < 20000; ++step) {
    ref_millis += 1u + rng() % 40u; // irregular calls, as a task that is preempted
    in = rngBetween(0.0, 8000.0);
    sp = (step % 3000 < 1500) ? 4000.0 : 5200.0;

    const uint32_t dice = rng() % 1000u;
    if (dice < 5) { // manual <-> automatic, seeding the output as the firmware does
      automatic = !automatic;
      if (automatic) {
        out = rngBetween(0.0, 300.0);
        pid.setOutput(out);
      }
      ref.SetMode(automatic);
      pid.setAutomatic(automatic, in);
    } else if (dice < 8) {
      const double lo = rngBetween(0.0, 120.0);
      const double hi = rngBetween(60.0, 255.0); // sometimes lo >= hi: must be ignored alike
      ref.SetOutputLimits(lo, hi);
      pid.setOutputLimits(lo, hi);
    } else if (dice < 10) {
      const int sample = static_cast<int>(rng() % 400u); // sometimes 0: ignored alike
      ref.SetSampleTime(sample);
      pid.setSampleTime(static_cast<uint32_t>(sample));
    } else if (dice < 12) {
      const double g = rngBetween(-0.01, 0.2); // sometimes negative: ignored alike
      ref.SetTunings(g, g * 2.0, g / 3.0, p_on_error);
      pid.setTunings(g, g * 2.0, g / 3.0);
    }

    const bool ref_done = ref.Compute();
    const bool pid_done = pid.compute(in, sp, ref_millis);
    TEST_ASSERT_EQUAL_MESSAGE(ref_done, pid_done, "one computed and the other did not");
    TEST_ASSERT_TRUE_MESSAGE(out == pid.output(), "the outputs differ"); // exact, not close
    computed += pid_done ? 1 : 0;
  }
  TEST_ASSERT_GREATER_THAN_INT(500, computed); // the comparison did exercise the loop
}

void test_same_numbers_as_the_library(void)
{
  run_against_reference(0.03, 0.05, 0.0, true, false);  // fan loop
  run_against_reference(0.03, 0.05, 0.01, true, false); // with a derivative term
  run_against_reference(0.03, 0.05, 0.01, false, false);
  run_against_reference(0.03, 0.05, 0.01, true, true);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_manual_computes_nothing);
  RUN_TEST(test_one_step_by_hand);
  RUN_TEST(test_first_step_is_due_at_once_then_every_sample);
  RUN_TEST(test_manual_to_automatic_without_a_jump);
  RUN_TEST(test_seed_outside_the_limits_is_brought_inside);
  RUN_TEST(test_fan_loop_numbers);
  RUN_TEST(test_integral_does_not_wind_up);
  RUN_TEST(test_sample_time_rescales_the_gains);
  RUN_TEST(test_reverse_direction);
  RUN_TEST(test_proportional_on_measurement);
  RUN_TEST(test_limits_in_automatic_clamp_at_once);
  RUN_TEST(test_negative_gains_are_ignored);
  RUN_TEST(test_clock_wrap);
  RUN_TEST(test_same_numbers_as_the_library);
  return UNITY_END();
}
