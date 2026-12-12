# incunest_dc_control

Control of the actuators of the motherBoard (block B of E1.2), as pure logic:
no hardware and no RTOS, so it builds and is tested on a PC
(`Firmware_DC/host_tests`: `test_dc_pid_v1`, `test_dc_fan_control`).

| File | What it is |
|---|---|
| `pid_v1.h` | The PID regulator. Reproduces the arithmetic of Arduino-PID-Library 1.2.1 (`PID_v1`, MIT), the one the four loops of the current firmware regulate with and were tuned on. A test compares it with that arithmetic over 80 000 steps, bit for bit. It replaces `pid_wrapper` of the current firmware, which is tested there but regulates nothing (finding H-33). |
| `fan_control.h` | The fan (step B1): open loop at the stored duty while it spins up, then a speed loop at 4000 rpm. Port of `turnFans()`, `fanPidApplyRam()` and the fan block of `PIDHandler()`. |
| `actuator_bench.h` | Bench orders (`POST /debug/act`): fan on, loop open or closed, another duty. Each one ends by itself. Development aid, not part of the product. |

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