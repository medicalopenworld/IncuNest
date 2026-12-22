/*
 * The 2G link of the motherBoard (E1.4): the task that owns the SIM800C.
 *
 * What to do and when is decided by modem_link (incunest_dc_net, pure and
 * tested on a PC); this task carries it out with esp_modem: VBAT, the AT
 * commands and PPP inside CMUX. Nothing else touches the modem.
 *
 * Off unless CONFIG_INCUNEST_DC_MODEM: the rest of the 2G stage (ThingsBoard
 * over PPP, the display, the update) is not there yet.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

struct ModemManagerStatus {
  bool enabled;
  bool crash_hold;     // not started this session: the last reset was a crash or a brownout
  const char *phase;   // modemPhaseName()
  const char *fault;   // modemFaultName(); "" when there is none
  uint32_t retry_in_s; // modem off: seconds to the next try
  int csq;             // 0..31, 99 = unknown, -1 = not read
  int reg_stat;        // last +CREG stat, -1 = not read
  char oper[24];
  char module[24];
  char ccid[24];
  char imei[20];
  char apn[24];        // APN of the link, "" without one
  bool ppp_up;
  bool answered;       // the modem answered AT since the boot
  bool sim_ready;      // +CPIN: READY since the boot
  bool sim_pin;        // the last try stopped because the SIM asks for a PIN
  uint8_t shown;       // ModemShown: what the display shows (CTRL,NET); 0 = off
  uint32_t tries, onlines, drops, fails;
  uint32_t boot_ms;    // VBAT on to the first answer, last try
  uint32_t net_ms;     // SIM ready to registered, last try
  uint32_t dial_ms;    // dial to the IP address, last time
  // Internal RAM, bytes free: before the first power on, with the modem on
  // and registered, with PPP up, and the lowest since boot.
  uint32_t mem_off_b, mem_on_b, mem_ppp_b, mem_min_b;
  // Bench: one TLS handshake through PPP, the first time the link is up.
  bool tls_done, tls_ok;
  uint32_t tls_ms;
  uint32_t mem_tls_b;
  int stack_free;
  char cclk[32];       // last answer to AT+CCLK?, as it came
  uint32_t clock_reads, clock_valid;
};

// Starts the task. Does nothing unless CONFIG_INCUNEST_DC_MODEM.
void modemManagerStart();

ModemManagerStatus modemManagerStatus();

// The time the mobile network gave (NITZ), as an epoch (UTC) of now, and its
// offset in quarters of an hour: true once per valid reading. For the
// communication task, which hands them to time_source and tz_source.
bool modemManagerTakeNetworkTime(uint32_t *epoch_utc, int *quarters);

// Try again soon if the modem is off and waiting (the SIM was just activated).
void modemManagerRetryNow();
