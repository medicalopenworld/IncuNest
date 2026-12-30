# incunest_dc_power

Power supply of the motherBoard (block B5 of E1.2). Pure logic: no hardware
and no RTOS, so it builds as an ESP-IDF component and on a PC, where
`Firmware_DC/host_tests` tests it.

| File | What it is |
| --- | --- |
| `charger_config.h` | What is written to which register of the BQ25730 charger on a V19, in order, with the constants of the current firmware (`Firmware/motherBoard/src/drivers/BQ25730.h`): 800 kHz, input limit 8 A, VINDPM 12.544 V, minimum system voltage 11 V, charge 1.92 A, absorption 14.4 V, float 13.648 V. Tested by `test_dc_charger_config`. |
| `charger_supervisor.h` | When the charger is configured and tried again (5 s to 5 min), the configuration written again when the mains come back, the charge policy by battery voltage and the step from absorption to float. Port of the charger part of `sensors_Task()` of the current firmware (`src/main.cpp`), where it had no tests. The writes go through `ChargerPort`. Tested by `test_dc_charger_supervisor`. |
| `charger_silence.h` | Whether the charger has stopped answering: 150 reads of its status register in a row without an answer (30 s), cleared by one answer. One of the three causes of the charger fault (alarm 24); the watch of the mains does not see it, because the CHRG_OK pin goes on giving a reading (PRB-148). Tested by `test_dc_charger_silence`. |
| `battery_persist.h` | When the percentage of the battery gauge is stored (every 5 points and on reaching 100), as `batt_gauge_persist()` of the current firmware. |

The detection of the mains (`mains_detector`), the charge policy
(`charge_policy`), the battery gauge (`battery_gauge`) and the retry wait
(`retry_backoff`) are in `incunest_dc_logic`, copied from the current firmware
with their tests.

## Differences with the current firmware, on purpose

- Float is entered only if the write of the float voltage succeeded; if not,
  it is tried again at the next reading. The current firmware marks float
  without looking at the result of the write.
- Every successful configuration restarts absorption, not only the one of the
  mains coming back: the configuration writes the absorption voltage.
- The messages of a failure that repeats are limited to one every 5 min.