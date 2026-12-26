/*
 * Link with the motherBoard: UART0 (IO43 TX, IO44 RX), 115200 8N1, protocol
 * of Firmware/PROTOCOL.md. UART0 is also the console of the ESP32: log lines
 * travel on the same wire, as in the current firmware, and the motherBoard
 * drops whatever does not start with "HMI,".
 *
 * Stage D1 (plan pantalla_dc_plan.md, approved by Alex on 2026-12-14). The
 * pure decisions live in components/incunest_dc_display_logic; this task
 * owns the UART and the timing:
 *   received  CTRL,STATE, CTRL,TEL, CTRL,DUTY, CTRL,TIME, CTRL,ALM (and
 *             ALM_HISTORY, ALM_DESC: D2), CTRL,PROBE, CTRL,VIT, CTRL,PPG (D3); any
 *             other line is counted and dropped (only its tag is logged:
 *             some carry personal data). Only a valid CTRL,STATE keeps the
 *             link alive (DispLinkWatch): without it the display has neither
 *             the state nor the alarms of the board.
 *   sent     at start HMI,BOOT, HMI,RTC_TIME (what the RTC of this board
 *             kept) and HMI,REQ,STATE until the first state arrives; then
 *             HMI,UI_READY once and HMI,HB,<n> every second, n being the
 *             loop counter of the user interface (UI_LoopCount()), so the
 *             board can later tell a frozen interface. A command line only
 *             when the operator changes something (DispCommandSender), never
 *             before the first state. HMI,ALM_SILENCE and HMI,ALM_RESET when
 *             the operator asks.
 *   buzzer    the display's own link-lost signal (DispLinkBuzzer), driven
 *             from this task so that a busy interface does not delay it.
 *
 * Every function here may be called from any task: they copy under a lock
 * and never block on the UART.
 */
#pragma once

#include <cstdint>

#include "disp_hw_test.h"
#include "disp_alarm_view.h"
#include "disp_board_state.h"
#include "disp_command.h"
#include "disp_profile.h"
#include "disp_service.h"
#include "disp_time_entry.h"
#include "disp_vitals.h"

struct BoardClock {
  uint32_t rtc_epoch_boot; // what the RTC of this board held at start, 0: nothing
  uint32_t seeds_sent;     // HMI,RTC_TIME lines sent
  uint32_t rtc_writes;     // times the RTC was written with the board's time (D6)
  bool time_known;         // a CTRL,TIME with a time since the link came up
  DispTime board_time;     // the last CTRL,TIME
  uint32_t board_time_age_ms;
};

struct BoardLinkCounters {
  uint32_t rx_lines;     // lines handed on by the line reader
  uint32_t rx_too_long;  // dropped for length
  uint32_t rx_malformed; // a known message that did not parse
  uint32_t rx_ignored;   // valid lines this stage does not use
  uint32_t rx_noise;     // not starting with "CTRL,"
  uint32_t rx_ppg;       // CTRL,PPG samples received
  uint32_t tx_commands;  // command lines sent
  uint32_t tx_language;  // of those, the ones that only repeat the language (D6)
  uint32_t tx_heartbeats;
  uint32_t uart_overflows;
};

// A copy of everything the screens need, taken in one go.
struct DispLinkSnapshot {
  bool alive;          // DispLinkWatch::alive(): a CTRL,STATE within the timeout
  bool lost;           // DispLinkWatch::lost(): the display's own link-lost condition
  uint32_t silence_ms;

  bool state_known;    // a CTRL,STATE since the link came up
  // A CTRL,STATE was ever received: `state` then holds the last one, also
  // with the link lost (state_known false). For what must not vanish with
  // the link, such as the box of a therapy the last state said was on.
  bool state_seen;
  uint32_t state_age_ms;
  DispState state;

  bool tel_known;
  uint32_t tel_age_ms;
  DispTel tel;

  bool duty_known;
  uint32_t duty_age_ms;
  DispDuty duty;

  // Last CTRL,NET: the 2G link (NET_MODEM_*), from a DC board.
  bool net_known;
  uint8_t net_modem;

  DispAlarmTable alarms; // texts of the CTRL,ALM lines
  // Pulse oximeter (stage D3): last CTRL,PROBE and CTRL,VIT. The waveform
  // comes through Communication_PpgFifo().
  bool probe_known;
  uint32_t probe_age_ms;
  uint8_t probe;
  bool vit_known;
  uint32_t vit_age_ms;
  DispVit vit;
  uint32_t ppg_dropped; // samples lost to a full queue

  // Last CTRL,ALM_HISTORY and CTRL,ALM_DESC, with a count that goes up with
  // each (0: none since start).
  DispAlarmHistory history;
  uint32_t history_seq;
  DispAlarmDesc desc;
  uint32_t desc_seq;

  DispCommandSender::Status cmd_status;
  DispIntent cmd_intent;

  bool buzzer_paused;
  uint32_t buzzer_pause_left_ms;

  BoardClock clock;
  // HMI,SET_TIME and its CTRL,TIME_ACK (stage D6).
  DispTimeRequest::Status time_req;
  // CTRL,SERVICE: hours of use and thresholds of the actuators, and the
  // HMI,SERVICE_DONE that waits for the board to confirm it (stage D6).
  DispServiceData service;
  // The hardware test of the board (E1.5).
  DispHwTest hw_test;
  BoardLinkCounters counters;
};

// Installs the UART and starts the communication task.
void Communication_Start(void);

// Copies the snapshot into *out (it is several kB: keep it static).
void Communication_Snapshot(DispLinkSnapshot *out);

// The operator asks for something. Returns what DispCommandSender::submit()
// returned; anything but Ok sends nothing.
DispBuild Communication_SubmitIntent(const DispIntent &intent);

// The screen has shown the result of the last intent.
void Communication_AcknowledgeIntent(void);

// HMI,ALM_SILENCE,<id>,<1|0>: pause or resume the audio of one condition.
void Communication_SilenceAlarm(int id, bool silence);

// HMI,ALM_RESET,<id>: manual reset of one latched alarm.
void Communication_ResetAlarm(int id);

// HMI,ALM_HISTORY_REQ: the board answers CTRL,ALM_HISTORY (history_seq).
void Communication_RequestAlarmHistory(void);

// HMI,ALM_DESC_REQ,<id>: the board answers CTRL,ALM_DESC (desc_seq).
void Communication_RequestAlarmDesc(int id);

// HMI,ALM_TEST: the board runs its alarm test, or refuses it while any alarm
// is present.
void Communication_AlarmTest(void);

// Bench only: a made-up pulse oximeter for `seconds` (the real lines of the
// board are dropped meanwhile), then CTRL,PROBE,4.
void Communication_BenchVitals(uint32_t seconds);
// Bench only: as if the board had reported these service hours of one
// actuator. The next real CTRL,SERVICE puts back what the board counts.
bool Communication_BenchService(unsigned id, uint32_t hours, uint32_t threshold_h);

// The CTRL,PPG samples, in order, for the one consumer (the lock screen).
DispPpgFifo *Communication_PpgFifo(void);

// Pauses the display's own link-lost signal (DispLinkBuzzer::pause()).
void Communication_PauseLinkBuzzer(void);

// Stage D6: the operator sets the time by hand. false while another order
// waits for its answer or when it cannot be queued; the result arrives in
// DispLinkSnapshot::time_req (Accepted, Rejected, or NoAnswer after
// DispTimeRequest::kTimeoutMs) and stays until acknowledged.
bool Communication_SetTime(const DispTimeFields &fields, int tz_quarters);
void Communication_AcknowledgeTime(void);

// Stage D6, service by hours of use. ServiceDone sends HMI,SERVICE_DONE for
// one actuator (ServiceActuator); false while another waits, without a known
// state of the board or for an actuator the board said nothing of. The
// outcome arrives in DispLinkSnapshot::service.done() (Recorded, or
// NotRecorded after DispServiceData::kDoneTimeoutMs) and stays until
// acknowledged. RequestService asks the board for a fresh report.
bool Communication_ServiceDone(uint8_t id);
void Communication_AcknowledgeService(void);
void Communication_RequestService(void);

// The hardware test of the board (E1.5). Start: false without a current
// state of the board or with the order queue full. Abort also closes the
// view of the last run. Confirm answers the step that waits for the
// operator (the buzzer).
bool Communication_HwTestStart(void);
void Communication_HwTestAbort(void);
void Communication_HwTestConfirm(bool ok);

// Stage D4, baby profiles. An order (built with disp_profile, no '\n') goes
// to the board when its state is known; false when the queue is full. The
// answers are kept with a count each that goes up with every answer: a screen
// notes the counts when it sends and takes the first answer after them.
struct DispProfileReplies {
  uint32_t list_seq, history_seq, weight_seq, ack_seq, range_seq;
  uint32_t ack; // seq of the last CTRL,PROFILE_ACK (0: refused)
};
bool Communication_SendProfileOrder(const char *line);
void Communication_ProfileReplies(DispProfileReplies *out);
void Communication_ProfileList(DispProfileList *out);
// The last CTRL,PROFILE_RANGE (stage D5): the range of neutral temperature
// the board answers to a weight or to an age typed by hand.
void Communication_ProfileRange(DispProfileRange *out);
void Communication_ProfileHistory(DispProfileHistory *out);
void Communication_WeightHistory(DispWeightHistory *out);
