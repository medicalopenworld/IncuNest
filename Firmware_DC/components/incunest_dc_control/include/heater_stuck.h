/*
 * A heater that takes current while it is ordered off (finding PRB-86), as pure
 * logic: no hardware and no RTOS. New in IncuNest-DC: the current firmware has
 * nothing like it.
 *
 * The heater of the V19 board hangs from two transistors in series: Q1, the
 * common enable of the actuators (ACTUATORS_EN, which also feeds the fan and
 * the phototherapy lamp), and Q2, its own PWM switch. If Q2 fails short, or
 * its gate is held high by anything, the heater is at full power for as long
 * as Q1 is closed, whatever duty the control writes, and Q1 is closed whenever
 * the fan runs. The thermal cut-outs write duty 0 too, so they would not stop
 * it either. The only thing left is to open Q1.
 *
 * What is looked at is the TOTAL current of the board (the system rail), not
 * the current monitor of the heater, which is not to be trusted (finding
 * PRB-61). Measured on a V19 in an incubator on 2026-12-20, 12 V supply:
 *   - fan on, heater off:                 0.32 to 0.34 A;
 *   - heater at 80 % of its duty:         6.7 to 7.0 A.
 * The other loads of the rail (lamp 0.7 A at most, the 5 V of the humidifier
 * and of the two other boards) cannot take the total to 3 A by themselves; a
 * heater on by itself takes it far above. Hence the limit.
 *
 *   1. The heater has to be at duty 0 for kHeaterStuckSettleMs before a
 *      reading counts: the monitor averages for half a second and is read
 *      every 200 ms, so the first readings after a switch-off still carry
 *      current of before.
 *   2. After that, kHeaterStuckSamples new readings in a row above the limit
 *      trip it. One reading at or below it starts the count again; so does a
 *      reading that is not a number.
 *   3. Tripped, it stays tripped until reset(): once Q1 is open the current
 *      is gone, and that must not close Q1 again.
 *
 * Without new readings it never trips: a system monitor that stopped
 * answering is not seen here.
 */
#pragma once

#include <cstdint>

inline constexpr float kHeaterStuckAmps        = 3.0f;
inline constexpr uint32_t kHeaterStuckSettleMs = 1500;
inline constexpr int kHeaterStuckSamples       = 5; // 1 s of readings every 200 ms

struct HeaterStuckInputs {
  bool heater_off;      // duty 0 is written to the heater in this cycle
  uint32_t current_seq; // counts the readings of the total current
  float current_a;      // total current of the board, in amperes
};

class HeaterStuckDetector {
 public:
  void reset();
  // Returns tripped().
  bool update(const HeaterStuckInputs &in, uint32_t now_ms);
  // For the bench: as if it had just been found, with no current measured.
  void trip() { tripped_ = true; }

  bool tripped() const { return tripped_; }
  // The reading that tripped it; 0 if it was not a reading.
  float tripAmps() const { return trip_amps_; }

 private:
  bool tripped_      = false;
  bool off_          = false; // the heater was off in the last cycle
  uint32_t off_ms_   = 0;     // since when
  uint32_t seq_      = 0;     // last reading looked at
  int over_          = 0;     // readings in a row above the limit
  float trip_amps_   = 0.0f;
};
