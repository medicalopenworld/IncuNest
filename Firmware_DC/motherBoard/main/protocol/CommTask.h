/*
 * Link with the Display_HMI: UART1 (IO15 TX, IO16 RX), 115200 8N1, protocol
 * of Firmware/PROTOCOL.md.
 *
 * Step A3 of E1.2 carries the whole protocol of the stages done so far:
 *   sent      CTRL,STATE (1 Hz and on request), CTRL,TEL (1 Hz), CTRL,DUTY
 *             (1 Hz), CTRL,TIME (10 s), CTRL,TIME_ACK, CTRL,SERVICE (on
 *             HMI,UI_READY, on request, after a service and every hour)
 *   received  the periodic command line, HMI,UI_READY, HMI,REQ,STATE,
 *             HMI,BOOT, HMI,RESTART_ACK, HMI,RTC_TIME, HMI,SET_TIME,
 *             HMI,SERVICE_REQ, HMI,SERVICE_DONE, HMI,WIFI (not applied)
 * Step A5 adds the alarms:
 *   sent      CTRL,ALM (on every change, with every CTRL,STATE while any is
 *             signalled, and when the language changes), the alarm fields of
 *             CTRL,STATE, CTRL,ALM_HISTORY and CTRL,ALM_DESC (on request)
 *   received  HMI,ALM_SILENCE, HMI,ALM_RESET, HMI,ALM_TEST,
 *             HMI,ALM_HISTORY_REQ, HMI,ALM_DESC_REQ, and the rising edge of
 *             the `mute` field of the command line
 * The lines of later stages (profiles, factory test...) are counted and
 * dropped; only their name is kept, never their fields.
 *
 * The command of the display is applied as the current firmware applies it,
 * minus the actuators: what would run and its set points are computed and
 * the settings are stored, but nothing moves in block A. CTRL,STATE therefore
 * reports `act` and `photo` as 0 and CTRL,DUTY as 0,0, so the display never
 * shows a therapy as running when nothing is.
 */
#pragma once

#include <cstdint>

#include "hmi_link.h"
#include "system/stored_settings.h"

struct HmiLinkStatus {
  bool ever_seen;      // at least one line of the display since start-up
  bool alive;          // a line in the last PROTO_HMI_LINK_TIMEOUT_MS
  uint32_t silence_ms; // time since the last line (0 if never seen)
  uint32_t last_line_ms; // esp_log_timestamp of the last line, 0 if never seen
  uint32_t rx_lines;     // lines starting with "HMI,"
  uint32_t rx_commands;  // of those, valid command lines
  uint32_t rx_malformed; // lines of a handled kind dropped as malformed
  uint32_t rx_unhandled; // lines of a later stage
  // Lines not starting with "HMI,", or too long. Not an error by itself: the
  // log output of the display travels on the same wire as the protocol.
  uint32_t rx_noise;
  uint32_t rx_injected;  // lines given by the bench (/debug/inject)
  int display_boots;     // HMI,BOOT: boot count of the display, -1 if unknown
  int display_last_reset;
  bool has_cmd;
  HmiCommand last_cmd;
  // What would be applied: actuation, loops, set points, language.
  int actuation;
  int control_mode;
  bool temperature_control;
  bool humidity_control;
  float desired_temperature;
  int desired_humidity;
  bool phototherapy_requested;
  int language;
  char last_unhandled[32]; // name of the last line of a later stage
};

// Installs the UART and starts the communication task.
void CommunicationHost_Init(const DeviceSettings &settings);

// true if the display has been heard in the last max_silence_ms, or has not
// been heard yet since start-up (as in the current firmware).
bool CommunicationHost_HmiAlive(uint32_t max_silence_ms);

HmiLinkStatus CommunicationHost_Status(void);

// Bench aid: handles `line` as if the display had sent it, in the
// communication task. false if it is too long or the queue is full.
bool CommunicationHost_InjectLine(const char *line);
