# incunest_dc_hmi_link

Pure logic of the link with the display (step A3 of E1.2), with no ESP-IDF
dependency, so it is tested on the PC (`host_tests/test_dc_hmi_link`).

- `hmiClassify()`: kind of a received line, in the order of `parse_line()` of
  the current firmware.
- `hmiParseCommand()`: the periodic command line; a malformed or out-of-range
  line is dropped whole.
- `hmiParseBoot()`, `hmiParseSetTime()`: `HMI,BOOT` and `HMI,SET_TIME`.
- `hmiLineTag()`: the name of a line without its fields, the only part kept of
  lines of later stages (some carry the name of the baby, `HMI,WIFI` carries a
  password).
- `hmiApplyCommand()`: what `Communication_Receiver()` of the current firmware
  does with a command, minus the actuators: loops and set points it would run,
  and the same NVS writes (same keys, types and conditions).
- `hmiFormatState()`: the `CTRL,STATE` line.

The communication task of the motherBoard (`motherBoard/main/tasks/CommTask.cpp`)
does the UART, the timing and the logging around these functions.
