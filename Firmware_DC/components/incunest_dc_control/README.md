# incunest_dc_control

Control of the actuators of the motherBoard (block B of E1.2), as pure logic:
no hardware and no RTOS, so it builds and is tested on a PC
(`Firmware_DC/host_tests`: `test_dc_pid_v1`, `test_dc_fan_control`,
`test_dc_fan_selftest`).

| File | What it is |
|---|---|
| `pid_v1.h` | The PID regulator. Reproduces the arithmetic of Arduino-PID-Library 1.2.1 (`PID_v1`, MIT), the one the four loops of the current firmware regulate with and were tuned on. A test compares it with that arithmetic over 80 000 steps, bit for bit. It replaces `pid_wrapper` of the current firmware, which is tested there but regulates nothing (finding H-33). |
| `fan_control.h` | The fan (step B1): open loop at the stored duty while it spins up, then a speed loop at 4000 rpm. Port of `turnFans()`, `fanPidApplyRam()` and the fan block of `PIDHandler()`. |
| `fan_selftest.h` | The start-up test of the fan, run once after a cold start: current between 0.03 and 0.8 A, whether there is a tachometer (stored when it changes), and, with one, the speed and the duty the loop settles at. Port of the fan part of `actuatorsTest()`. What it finds is declared to the alarms (fan failure, blocked air outlet). |
| `actuator_bench.h` | Bench orders (`POST /debug/act`, one line: `fan=on for=60`, `fan=auto`, `loop=open\|closed\|stored`, `tach=yes\|no\|stored`, `ctl=<1..255>\|stored`, `selftest`, `clear`). Each one ends by itself. Development aid, not part of the product. |

What moves the pins is in the motherBoard: `main/drivers/fan_pwm.*` and
`main/modules/actuators/actuators_module.*`. The alarms of the fan (fan
failure and blocked air outlet) are detectors of `incunest_dc_alarms`.

## Differences with the current firmware

- The open-loop part of the fan ran once per line of the display (about once a
  second); here everything runs in every cycle of the control task, so an
  order to stop takes effect at once.
- What an alarm cut (`must_cut`: undervoltage, or heater fault without
  tachometer) does to the fan is kept as it is today, which on the V19 does not
  stop a fan wired to J5 (it does stop a two-wire fan on J3): finding H-47, to
  be decided before B2.
- The start-up test drives the fan only. Today it also switches on the heater
  and the lamp to measure them; those parts come with B2 and B4. The fan is not
  switched off between the phases of the test, its current is sampled at 5 Hz,
  and a test without current readings declares a fan failure instead of
  passing.
- Kept as it is today, and registered as findings: the test decides again on
  every cold start whether the unit has a tachometer, so a tachometer that
  fails turns the unit into one without tachometer, with no speed loop and no
  fan alarms, and nobody is told (H-51); with a tachometer, the failure the
  test declares is withdrawn by the first cycle of the alarms (H-52).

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

Not verified, because they need a four-wire fan on J5 (or an oscilloscope):
`FAN_CTL`, the tachometer, the speed loop, the fan failure by speed and the
blocked air outlet.