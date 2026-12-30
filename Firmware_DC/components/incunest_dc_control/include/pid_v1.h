/*
 * The PID regulator of IncuNest-DC.
 *
 * The four loops of the current firmware (air, skin, humidity, fan speed)
 * regulate with Arduino-PID-Library 1.2.1 ("PID_v1", Brett Beauregard, MIT
 * licence). Their gains were tuned on real units with that arithmetic, so this
 * class reproduces it step by step: same order of operations, same clamping of
 * the integral term, same bumpless change from manual to automatic.
 *
 * What changes is the shape, so that it runs on a PC (host_tests/
 * test_dc_pid_v1) and the regulator under test is the one that regulates
 * (finding PRB-33):
 *   - no pointers to the variables of somebody else: the input and the set
 *     point are given to compute(), the output is read with output();
 *   - no millis(): the time is given by the caller.
 *
 * Correspondence with PID_v1:
 *   PID(...)                 PidV1(...)        manual, limits 0..255, 100 ms
 *   *myOutput = x            setOutput(x)
 *   SetMode(AUTOMATIC)       setAutomatic(true, input)
 *   SetMode(MANUAL)          setAutomatic(false, input)
 *   Compute()                compute(input, setpoint, now_ms)
 *   SetOutputLimits, SetSampleTime, SetTunings: the same names.
 */
#pragma once

#include <cstdint>

class PidV1 {
 public:
  enum class Proportional : uint8_t { OnError, OnMeasurement }; // P_ON_E, P_ON_M
  enum class Direction : uint8_t { Direct, Reverse };

  // `now_ms`: the time of construction. The objects of the current firmware
  // are built before the clock starts (0); the first compute() after going to
  // automatic is then always due.
  PidV1(double kp, double ki, double kd, Proportional p_on, Direction direction,
        uint32_t now_ms = 0);

  // One step if the regulator is in automatic and a sample time has gone by
  // since the last one. Returns whether a new output was computed.
  bool compute(double input, double setpoint, uint32_t now_ms);

  // Manual to automatic starts from the present output and the present input
  // (no jump). Automatic to automatic and anything to manual change nothing
  // else.
  void setAutomatic(bool automatic, double input);
  bool automatic() const { return automatic_; }

  // What the owner writes to the output while in manual. In automatic the next
  // compute() overwrites it.
  void setOutput(double output) { output_ = output; }
  double output() const { return output_; }

  // Ignored if min >= max. In automatic the output and the integral term are
  // brought inside the new limits at once.
  void setOutputLimits(double min, double max);
  // Ignored if 0. The gains are rescaled so that the response stays the same.
  void setSampleTime(uint32_t sample_ms);
  // Ignored if any gain is negative.
  void setTunings(double kp, double ki, double kd);
  void setTunings(double kp, double ki, double kd, Proportional p_on);

  double outputSum() const { return output_sum_; } // integral term, for diagnosis
  uint32_t sampleTimeMs() const { return sample_ms_; }

 private:
  double kp_ = 0.0, ki_ = 0.0, kd_ = 0.0; // working gains (per sample)
  Proportional p_on_;
  Direction direction_;
  double out_min_ = 0.0, out_max_ = 255.0;
  uint32_t sample_ms_ = 100;
  uint32_t last_ms_;
  double output_     = 0.0;
  double output_sum_ = 0.0;
  double last_input_ = 0.0;
  bool automatic_    = false;
};
