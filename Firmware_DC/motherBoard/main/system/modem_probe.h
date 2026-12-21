/*
 * Bench probe of the 2G path (E1.4, step 1): modem on, SIM, signal, PPP and
 * one TLS handshake over PPP, with the internal RAM read after each stage.
 *
 * It is a measurement, not the product: it runs once, some seconds after the
 * boot, only when CONFIG_INCUNEST_DC_MODEM_PROBE is set, and it switches the
 * modem off when it ends. The modem manager of the product replaces it.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

// Internal RAM (not PSRAM) at one moment of the probe; 0 = not reached.
struct ModemProbeMem {
  uint32_t free_b;    // free now
  uint32_t largest_b; // largest free block now
  uint32_t min_b;     // lowest free figure since boot
};

struct ModemProbeStatus {
  bool enabled;
  const char *stage;  // where the probe is, or where it stopped
  const char *error;  // "" while nothing failed
  bool at_ok;         // the modem answered AT
  uint32_t at_ms;     // from VBAT on to the first answer
  bool sim_ready;     // +CPIN: READY
  int csq;            // 0..31, 99 = unknown, -1 = not read
  int ber;
  char oper[24];      // operator name, as the modem gives it
  char creg[24];      // answer to AT+CREG?
  char cops[40];      // answer to AT+COPS?
  char ccid[24];      // number of the SIM card
  uint32_t net_ms;    // from the SIM ready to the registration (or to giving up)
  char module[24];    // model the modem reports
  char apn[24];       // APN the PPP session came up with
  bool ppp_up;
  uint32_t ppp_ms;    // from the dial to the IP address
  bool tls_ok;
  uint32_t tls_ms;    // DNS + TCP + TLS handshake over PPP
  char tls_host;      // 'o' own server, 'p' public fallback, '-' none
  uint32_t ppp_drops; // PPP lost its address while the probe held it
  ModemProbeMem before, modem_on, ppp, tls, hold_end, after;
};

// Starts the probe task. Does nothing unless CONFIG_INCUNEST_DC_MODEM_PROBE.
void modemProbeStart();

ModemProbeStatus modemProbeStatus();
