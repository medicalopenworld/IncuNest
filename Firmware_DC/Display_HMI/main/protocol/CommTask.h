/*
 * Link with the motherBoard: UART0 (IO43 TX, IO44 RX), 115200 8N1, protocol
 * of Firmware/PROTOCOL.md. UART0 is also the console of the ESP32: log lines
 * travel on the same wire, as in the current firmware, and the motherBoard
 * drops whatever does not start with "HMI,".
 *
 * Stage E1.1: this display shows measurements and commands nothing.
 *   received  CTRL,TEL, CTRL,STATE and CTRL,TIME (every other line is counted
 *             and dropped)
 *   sent      HMI,UI_READY once, then a line every second as heartbeat:
 *             HMI,REQ,STATE until the state of the board is known, and after
 *             that the command line carrying back exactly what the board
 *             reported, so that this display never changes what a board does.
 *             HMI,RTC_TIME with the time of the RTC of this board, at start
 *             and each time the board says it has no time. The board decides
 *             what its time is; this display only offers what its RTC kept.
 */
#pragma once

#include <cstdint>

// Last CTRL,TEL. A value is valid only if its *_valid is true.
struct BoardTelemetry {
  bool air_valid;
  double air_c;
  bool skin_valid;
  double skin_c;
  bool humidity_valid;
  double humidity_pct;
};

// Fields of the last CTRL,STATE that this stage uses.
struct BoardState {
  int actuation;
  int controlMode;
  double desiredAirTemperature;
  double desiredSkinTemperature;
  double desiredHumidity;
  int phototherapyMode;
  int serialNumber;
  int hwNum;
  char hwRev;
  char fwVer[20];
  int skinModeEnabled;
  int photoMinutesRemaining;
  int language;
  unsigned alarmBitmask;
};

// Time. Epochs are UTC seconds; 0 means "none".
struct BoardClock {
  uint32_t rtc_epoch_boot; // what the RTC of this board held at start
  uint32_t seeds_sent;     // HMI,RTC_TIME lines sent
  uint32_t board_epoch;    // time of the board (CTRL,TIME), brought to now
  int board_time_src;      // Proto_TimeSource: what set the clock of the board
  int tz_quarters;         // time-zone offset the board uses, in quarters of an hour
  int tz_source;           // TzSource
};

struct BoardLinkStatus {
  bool alive;       // a line of the board in the last PROTO_BOARD_LINK_TIMEOUT_MS
  bool state_known; // a CTRL,STATE since the link came up
  bool tel_known;   // a CTRL,TEL since the link came up
  uint32_t rx_lines;
  uint32_t rx_malformed;
  uint32_t rx_ignored; // valid lines this stage does not use
  uint32_t rx_noise;   // not starting with "CTRL,", or too long
  BoardTelemetry tel;
  BoardState state;
  BoardClock clock;
};

// Installs the UART and starts the communication task.
void Communication_Start(void);

BoardLinkStatus Communication_Status(void);
