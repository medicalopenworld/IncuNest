# incunest_dc_sensing

Signal processing of the sensors of the motherBoard (step A4 of E1.2). Pure
logic, no ESP-IDF dependency, tested on the PC (`host_tests`).

- `butterworth.h`: even-order Butterworth low-pass written for IncuNest-DC
  from the textbook design (analog prototype, bilinear transform with
  pre-warping, second-order sections in float). It replaces the GPL-3.0
  library of the current firmware (finding PRB-17) with the same response:
  `test_dc_butterworth` checks it against SciPy (`gen_reference.py`).
- `skin_probe` and `skin_chain`: skin probe from millivolts to the temperature
  of the device: faults by resistance, YSI 400 table, filter (0.5 Hz at
  5 Hz), two-point calibration, fine tuning, clamp at 0, in the order of
  `applyNTCResult()` of the current firmware.
- `charger_adc`: status and ADC registers of the BQ25730, with the scales of
  `charge_status()` of the current firmware.
- `fan_speed`: fan speed from the tachometer periods, as `fanSpeedHandler()`
  (finding PRB-39 on its filter). The edge filter in front, `fan_tach.h`, is in
  `incunest_dc_logic`.

The hardware side (I2C, interrupt, task) is in `motherBoard/main`.
