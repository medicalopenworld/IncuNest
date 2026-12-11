/*
 * Link with the Display_HMI: UART1 (IO15 TX, IO16 RX), 115200 8N1, protocol
 * of Firmware/PROTOCOL.md.
 *
 * Stage E1.1 carries what the display needs to show real measurements:
 *   sent      CTRL,STATE (1 Hz and on request), CTRL,TEL (1 Hz), CTRL,TIME (10 s)
 *   received  the periodic HMI command line, HMI,UI_READY, HMI,REQ,STATE,
 *             HMI,RTC_TIME
 * Every other line of the display is counted and dropped.
 *
 * The command of the display is stored and echoed back, as today, but NOT
 * applied: this stage drives no actuator. CTRL,STATE therefore reports
 * `act` and `photo` as 0 whatever the display asks for, so the display never
 * shows a therapy as running when nothing is.
 */
#pragma once

#include <cstdint>

#include "system/stored_settings.h"

// Last command line of the display. Fields as in the current firmware.
typedef struct {
  int actuation;
  int controlMode;
  double desiredAirTemperature;
  double desiredSkinTemperature;
  double desiredHumidity;
  int phototherapyMode;
  int muteAlarm;
  int language;
  int skinModeEnabled;
  int photoMinutesRemaining;
} HMI_CommandMessage;

struct HmiLinkStatus {
  bool ever_seen;      // at least one line of the display since start-up
  bool alive;          // a line in the last PROTO_HMI_LINK_TIMEOUT_MS
  uint32_t silence_ms; // time since the last line (0 if never seen)
  uint32_t rx_lines;     // lines starting with "HMI,"
  uint32_t rx_commands;  // of those, valid command lines
  uint32_t rx_malformed; // command or time lines dropped as malformed
  uint32_t rx_unhandled; // lines this stage does not handle yet
  // Lines not starting with "HMI,", or too long. Not an error by itself: the
  // log output of the display travels on the same wire as the protocol.
  uint32_t rx_noise;
  HMI_CommandMessage last_cmd;
  char last_unhandled[40]; // start of the last unhandled line
};

// Installs the UART and starts the communication task.
void CommunicationHost_Init(const StoredSettings &settings);

// true if the display has been heard in the last max_silence_ms, or has not
// been heard yet since start-up (as in the current firmware).
bool CommunicationHost_HmiAlive(uint32_t max_silence_ms);

HmiLinkStatus CommunicationHost_Status(void);
