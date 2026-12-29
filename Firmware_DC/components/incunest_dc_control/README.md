# incunest_dc_control

Control of the actuators of the motherBoard (block B of E1.2), as pure logic:
no hardware and no RTOS, so it builds and is tested on a PC
(`Firmware_DC/host_tests`: `test_dc_pid_v1`, `test_dc_fan_control`,
`test_dc_fan_selftest`, `test_dc_heater_control`, `test_dc_heater_selftest`,
`test_dc_heater_stuck`, `test_dc_heater_lock`, `test_dc_humidifier_control`,
`test_dc_phototherapy_control`,
`test_dc_phototherapy_timer`, `test_dc_hw_test`).

| File | What it is |
|---|---|
| `pid_v1.h` | The PID regulator. Reproduces the arithmetic of Arduino-PID-Library 1.2.1 (`PID_v1`, MIT), the one the four loops of the current firmware regulate with and were tuned on. A test compares it with that arithmetic over 80 000 steps, bit for bit. It replaces `pid_wrapper` of the current firmware, which is tested there but regulates nothing (finding PRB-33). |
| `fan_control.h` | The fan (step B1): open loop at the stored duty while it spins up, then a speed loop at 4000 rpm. Port of `turnFans()`, `fanPidApplyRam()` and the fan block of `PIDHandler()`. |
| `fan_selftest.h` | The start-up test of the fan, run once after a cold start: current between 0.03 and 0.8 A, whether there is a tachometer (stored when it changes), and, with one, the speed and the duty the loop settles at. Port of the fan part of `actuatorsTest()`. What it finds is declared to the alarms (fan failure, blocked air outlet). |
| `heater_control.h` | The heater (step B2): the air loop and the skin loop, the current ramp, the supply cap and the alarm gate. Port of `startPID()`, `PIDHandler()` and `heaterPowerConsumptionCheck()`. Its header lists, one by one, what is reproduced and what is different. |
| `heater_selftest.h` | The start-up test of the heater, run after that of the fan on a cold start: full duty for 1.5 to 8 s, current between 1.5 and 13 A. A failure is declared to the alarms (heater fault: medium priority, latching, blocks the start of the control). |
| `heater_stuck.h` | A heater that takes current while duty 0 is written to it (finding PRB-86), found in the total current of the board. New in IncuNest-DC. See its section below. |
| `heater_lock.h` | The heater fault and the stuck heater kept in NVS, so that a restart by software does not bring the heat back (findings PRB-42 and PRB-88). New in IncuNest-DC. See its section below. |
| `humidifier_control.h` | The humidifier (step B3, on the bench since 2026-12-13): the humidity loop (on-time from 0 to 95 % of a window of 5 s) and the overload of its connector. Port of `startPID(humidityPID)`, the humidity block of `PIDHandler()` and `checkUsbFault()`. The differences with the current firmware are at the top of the file. |
| `phototherapy_control.h` | The phototherapy lamp (step B4; in the motherBoard since 2026-12-13, tried on the bench V19 that day): the switch-on, the 3 s of settling, the current loop at 0.45 A (one count of PWM up a second at most, up to 20 down), the seed for the next sessions, the lamp fault and the switch-off for too much current (above 2.0 A in 3 readings in a row, finding PRB-71; new in IncuNest-DC). Port of `applyPhotoState()` and of the lamp part of `currentMonitor()`; the step of the loop and the decision of the fault are `photo_slew` and `photo_fault` of `incunest_dc_logic`, unchanged. The differences with the current firmware are at the top of the file. |
| `phototherapy_timer.h` | The timer of the phototherapy (step B4; used by the communication task of the motherBoard since 2026-12-13, tried on the bench V19 that day): the three cases of a line of the display, the expiry, what to store and when, and the latch against a late line (`photo_expiry_latch` of `incunest_dc_logic`). Port of the timer of `CommTask.cpp`. It writes nothing: it says what to store. |
| `hw_test_judge.h` | What decides each step of the HARDWARE TEST (E1.5): limits (standby below 1.0 A; heater at duty 102 for 4 s between 0.6 and 6.5 A; lamp at duty 26 for 3 s, reversed or off below 0.05 A; humidifier rise between 0.020 and 0.800 A), the average of the end of each switch-on and the verdict with its detail. Each run is judged by its own measurements only (PRB-107). The task that runs the steps is `system/hw_test.cpp` of the motherBoard. Test: `test_dc_hw_test`. |
| `actuator_bench.h` | Bench orders (`POST /debug/act`, one line: `fan=on for=60`, `fan=auto`, `loop=open\|closed\|stored`, `tach=yes\|no\|stored`, `ctl=<1..255>\|stored`, `selftest`, `heat=<1..255> for=<s>` (10 s by default, 120 at most; it brings the fan, obeys the alarm cut and stops above the stored current limit; no ramp and no supply cap), `heat=off`, `heattest`, `stucktest`, `lockclear`, `hum=on\|off`, `lamp=<1..255> for=<s>` (5 s by default, 60 at most; it brings the fan, obeys the alarm cut and stops above 0.60 A; open loop), `lamp=off`, `clear`). Each one ends by itself. Development aid, not part of the product. |

What moves the pins is in the motherBoard: `main/drivers/fan_pwm.*`,
`main/drivers/heater_pwm.*`, `main/drivers/lamp_pwm.*` and `main/modules/actuators/actuators_module.*`
(which also writes the supply switch of the humidifier, and takes the bench
order `hum=on`, 5 s unless `for=` says otherwise and 60 s at most). The alarms of the fan (fan
failure and blocked air outlet) are detectors of `incunest_dc_alarms`.

## Differences with the current firmware

- The open-loop part of the fan ran once per line of the display (about once a
  second); here everything runs in every cycle of the control task, so an
  order to stop takes effect at once.
- An alarm cut of the fan (`must_cut`: undervoltage, heater fault without
  tachometer, or a heater that takes current while ordered off) takes the
  common enable of the actuators down as well, since 2026-12-26 (finding
  PRB-47). In the current firmware, and here until then, the cut only took the
  supply output of the fan to 0, which on the V19 does not stop a fan wired to
  J5 (it does stop a two-wire fan on J3) and sheds no load.
- The start-up test drives the fan only. Today it also switches on the heater
  and the lamp to measure them; those parts come with B2 and B4. The fan is not
  switched off between the phases of the test, its current is sampled at 5 Hz,
  and a test without current readings declares a fan failure instead of
  passing.
- The tachometer interrupt is registered as IRAM-safe, so it keeps timing the
  edges during a flash write. Today the interrupts of Arduino are not
  (`CONFIG_ARDUINO_ISR_IRAM` is off): an edge that arrives during a flash write
  is served late. The price here is that nothing the interrupt reaches may
  live in flash, which `tools/check_isr_iram.py` checks.
- **The tachometer is mandatory** (finding PRB-51). In the current firmware the
  test decides again on every cold start whether the unit has a tachometer,
  so a tachometer that fails turns the unit into one without, with no speed
  loop and no fan alarms, and nobody is told. Here a test without a speed
  reading declares the fan failure, and the unit is never taken as "without":
  what is stored about it is not obeyed (only a tachometer seen is written,
  for the current firmware to read). Only the bench word `tach=no` makes a
  unit work without one.
- **The fan failure of the start-up test stays** (finding PRB-52). In the current
  firmware the first cycle of the alarms withdraws it, because the fan is off
  once the test ends. Here it goes only when the fan, energised and past its
  spin-up, turns well (`alarm_detectors.cpp`).

## Bench of 2026-12-13

The V19 of the bench has a two-wire fan on the FAN AUX terminals of J3 (J3-3
is FAN+, J3-4 is FAN-; J3-1 and J3-2 are the heater), so there is neither a
speed control nor a tachometer there. Seen with that fan: first activation by
bench order (0.13 A at 12 V, heater and lamp at 0 A, the order expires by
itself); the fan follows the order of the display; the start-up test after a
cold start (0.136 A, "no tachometer", 4.6 s); a cold start without the fan
(0.000 A, fan failure declared 9.5 s after the reset, shown and sounded by the
display); a simulated undervoltage stops the fan 2 ms after the alarm and it
comes back when the alarm is withdrawn. Longest cycle of the control task:
0.8 ms.

The same afternoon a four-wire fan of the new kits went to J5, with its
heater on J3-1 and J3-2. Seen with it: the start-up test finds the tachometer
(0.073 A, 3505 rpm at duty 130) and stores it; the loop holds 4000 rpm within
15 rpm at duty 146-148; `FAN_CTL` in open loop gives 6340 rpm at 255, 5130 at
200, 2810 at 100 and 1040 at 40; unplugging the fan while it runs raises the
fan failure 5 s after the speed is lost, and plugging it back withdraws it as
soon as the speed passes 3300 rpm. A simulated undervoltage does not stop this
fan (PRB-47, now measured).

That day the board restarted by itself: the tachometer interrupt reached a
function in flash (see `fan_tach_input.cpp` and `tools/check_isr_iram.py`).
Fixed, and 180 flash writes with the fan at 4000 rpm went by without a
restart.

Not verified yet: the blocked air outlet with a real stimulus (see below).

## The heater (B2)

Differences with the current firmware, on purpose:

- **One temperature loop at a time** (PRB-54, decided by Alex on 2026-12-14).
  There, a change of mode with the control on leaves both loops computing
  towards the same set point, each with its own temperature, and the heater
  gets the output of the last one to compute. Here the other loop is stopped
  and the new one comes in as after switching the control on.
- `CTRL,DUTY` carries the duty really written (PRB-58).
- After a reset that restores, the echo to the display is the resumed order
  from the first `CTRL,STATE` (PRB-63); there it is "off" until the first
  command of the display, and the display adopts every echo.
- The current ramp takes 51 s from 1 to 255 instead of 28 s: the current is
  sampled every 200 ms.
- Protections added: no heat without a valid reading of the sensor of the mode
  in force (the last good reading is used for up to 5 s, the time its alarm
  takes); a loop never starts on a reading that is not a number, and an output
  that is not a number is zero; the control task never writes more than the
  supply cap; no heat without the alarms task; the heater test runs only if
  the fan passed its own; the heater and the common enable are brought down
  before a restart by software, which does not reset the PWM peripheral
  (PRB-59).

Kept as it is today, each with its finding: the integral gain of the skin
loop is never removed once it is on (PRB-56); an alarm of heater fault, fan
failure or undervoltage stops the control on the next line of the display and
the control starts again by itself when the alarm goes (PRB-55); on the V19 fed
with 12 V through J9 the supply is classified as "battery" and the heater is
capped at 80 % (PRB-53; 40 % until 2026-12-21, as the current firmware until
its 18.72.0); a warm restart does not repeat the start-up test. It no longer
forgets an earlier heater fault: see "The faults of the heater that outlive a
restart" below.

## The heater that takes current while ordered off (finding PRB-86)

`heater_stuck.h`. New in IncuNest-DC. If the switch of the heater (Q2 of the
V19 board) fails short, the heater is at full power for as long as the common
enable of the actuators is up, whatever duty is written. The detector looks at
the total current of the board while duty 0 is written to the heater: above
3.0 A in 5 readings in a row, after 1.5 s for the readings to settle, it trips
and stays tripped. The control task then keeps the common enable down until
the unit is switched off and on, and declares `ALARM_HEATER_STUCK_ON` (HIGH).
The bench word `stucktest` trips it by hand, with no heat, to see what follows.

## The faults of the heater that outlive a restart (findings PRB-42 and PRB-88)

`heater_lock.h`. New in IncuNest-DC. A heater fault asks to switch the unit
off, check the wiring and switch it on. In the current firmware a restart that
resumes the therapy (a panic, the watchdog, an update) starts with no alarm
and skips the start-up test, so the heat comes back. Here one byte in NVS
(`mb_state:heater_lock`) keeps `ALARM_HEATER_FAULT` and
`ALARM_HEATER_STUCK_ON`:

- it is written when either alarm is declared;
- after a restart that resumes, the alarms are declared again at once, the
  control orders no heat and, for the stuck heater, the common enable stays
  down;
- only the start-up test of the heater, passed on a cold start, lifts it. A
  cold start whose test fails, cannot be done or is not reached declares the
  alarms again.

The fault of the current sensor (`ALARM_HEATER_SENSOR_FAULT`) is not kept:
it ends by itself (finding PRB-41, `alarm_detectors.h`). The bench word
`lockclear` lifts the lock without a cold start: the bench build only.

## Bench of 2026-12-13 and 2026-12-14 (heater)

Heater of the new kits on J3-1 and J3-2, 12 V and 20 A on J9, air sensor
about 5 cm from the heater outlet. Not an incubator.

- Current in open loop: 0.22 A at duty 10, 0.54 A at 25, 1.40 A at 60, 2.6 A
  at 102, 4.9 A at 180, 7.9 A at 255. At 255 held for 30 s it rose from 7.5 A
  to 12 A and was still rising (PRB-62): full power has not been held since.
- Start-up test: passes with 7.0 to 7.5 A in 3 s; without the heater it fails
  at 16 s and the heater fault is announced, cuts and blocks the start.
- Forced alarms 1, 2, 3, 4, 5, 6, 8, 10, 12 and 17 cut the heater; 7, 9, 11,
  13, 14, 15 and 16 do not. With a real stimulus: skin probe unplugged in skin
  mode (4.8 s; then the display changes to air mode by itself, PRB-60), fan
  stopped (5 s, heater at 0 within 11 ms), air above the set point (alarm 8),
  and both thermal cut-outs after the full-power test.
- Air mode: 22 to 34.8 degC in about 4 min at the cap (duty 102), then within
  0.15 degC at duty 76 to 100. Skin mode, probe in the air stream: 36.0 to
  36.6 degC for a set point of 36.5, period about 50 s.
- Change of mode with the control on (air, skin, air): one loop each time and
  the duty back at 1 and up with the ramp.
- Control resumed 1.2 s after a restart by software, and kept on by the
  display.
- After about 43 s of heater at duty 102 the secondary INA3221 (heater and
  humidifier) reads 0 V and about -60 mV of shunt on both channels until 2 to
  3 s after the heater stops (PRB-61). Not at duty 25 nor at 255.

Two defects of DC were found and fixed in these tests: a failed heater test
was not announced (the alarm engine refused the declaration), and a loop
started before the first reading of the sensor gave an output that was not a
number, which the PWM driver turned into full duty for 4 s.

Not verified: the blocked air outlet with a real stimulus (on this bench the
fan duty goes from 136 to 154 with the outlet covered, and the threshold is
220; to be done in the complete incubator), full power held, the fall of the
ramp above the current limit (host tests only), supplies of 24 V and under
16 V, and a long regulation compared with the current firmware.