// The 2G link of the motherBoard, pure part (E1.4): what the modem task
// decides, without ESP-IDF, so that it builds and is tested on a PC.
//
// The modem is a SIM800C used as a plain PPP link (esp_modem); the network
// and TLS live in the ESP32-S3. This machine says what to do next: switch the
// modem on, look for the SIM, wait for the network, dial with each APN, watch
// the link, and what to do when any of that fails.
//
// Kept from the current firmware: the APN list and its order, one APN after
// another with 10 s between them, the registration checked every 30 s once
// the link is up, VBAT off for at least 2 s on a restart.
//
// Different on purpose:
//   - A modem that cannot get a link is switched OFF and tried again later,
//     with the wait growing from 30 s to 30 min. The current firmware
//     restarts it every 30 s for ever, with no SIM as well, and says nothing.
//   - Why there is no link is kept (no answer, no SIM, PIN asked, refused by
//     the network, no network, no data), for the display and the telemetry.
//   - No PIN is ever sent: a wrong one costs one of three attempts. The
//     current firmware sends a fixed one once per start.
//   - One failed check of the registration does not drop a link that works:
//     under load the answer can be late. It takes two explicit "not
//     registered" in a row.
#pragma once

#include <stddef.h>
#include <stdint.h>

// GPRS_APN, GPRS_APN2 and GPRS_APN3 of the current firmware, in its order.
constexpr size_t kModemApnCount = 3;
const char *modemApn(size_t index);

constexpr uint32_t kModemOffMinMs       = 2000;   // MODEM_PC_OFF_MIN_MS
constexpr uint32_t kModemBootSettleMs   = 3000;   // the SIM800C needs about 3 s after VBAT
constexpr uint32_t kModemBootBudgetMs   = 45000;  // gsm_at of the hardware test
constexpr uint32_t kModemSyncEveryMs    = 500;
constexpr uint32_t kModemSimBudgetMs    = 15000;  // gsm_sim of the hardware test
constexpr uint32_t kModemSimEveryMs     = 1000;
constexpr uint32_t kModemNetBudgetMs    = 120000;
constexpr uint32_t kModemDeniedBudgetMs = 60000;  // refused all this time: give up for now
constexpr uint32_t kModemNetEveryMs     = 2000;
constexpr uint32_t kModemDialBudgetMs   = 75000;  // the September port measured up to 75 s
constexpr uint32_t kModemApnPauseMs     = 10000;  // TX_GPRS_RECONNECT_MS
constexpr uint32_t kModemOnlineCheckMs  = 30000;  // GPRS_ATTACH_RECHECK_INTERVAL

// The wait with the modem off after each failure in a row; the last one repeats.
constexpr uint32_t kModemBackoffMs[] = {30000, 60000, 120000, 300000, 900000, 1800000};
constexpr size_t kModemBackoffSteps  = sizeof(kModemBackoffMs) / sizeof(kModemBackoffMs[0]);

enum class ModemPhase : uint8_t {
  Off,     // VBAT off, waiting for the next try
  Boot,    // VBAT on, waiting for the first answer to AT
  Sim,     // waiting for the SIM
  Network, // waiting for the registration
  Dial,    // PPP coming up with one APN
  Online,  // PPP up
};

enum class ModemFault : uint8_t {
  None,
  NoAnswer,  // the modem did not answer AT
  NoSim,     // the SIM never got ready
  PinNeeded, // the SIM asks for a PIN or a PUK
  Denied,    // the network refuses the SIM (+CREG: x,3)
  NoNetwork, // no registration in time
  NoData,    // registered, but PPP did not come up with any APN
};

// What the task must do now. It does it and reports back in the next step.
enum class ModemDo : uint8_t {
  Nothing,
  PowerOn,     // VBAT on and the modem device created
  PowerCut,    // PPP closed if it can, the device destroyed, VBAT off
  Sync,        // AT
  ReadSim,     // AT+CPIN?
  ReadNetwork, // AT+CREG? (and the signal)
  Dial,        // set the APN and bring PPP up
  HangUp,      // back to command mode
};

enum class ModemSim : uint8_t { Unknown, Ready, PinNeeded };

// +CREG: <n>,<stat>. -1 = the modem did not answer.
constexpr int kModemRegUnknown  = -1;
constexpr int kModemRegHome     = 1;
constexpr int kModemRegDenied   = 3;
constexpr int kModemRegRoaming  = 5;

struct ModemLinkIn {
  uint32_t now_ms;
  ModemDo done;   // the action of the previous step, carried out
  bool ok;        // it worked (Sync, Dial)
  ModemSim sim;   // answer to ReadSim
  int reg_stat;   // answer to ReadNetwork
  bool ppp_up;    // PPP has an address now
};

struct ModemLinkOut {
  ModemDo action;
  size_t apn_index; // for Dial
};

struct ModemLink {
  ModemPhase phase;
  ModemFault fault;      // why the last try ended; None once online
  uint32_t since_ms;     // start of the phase
  uint32_t last_do_ms;   // last action of the phase
  uint32_t wait_ms;      // Off: how long before the next try
  uint32_t denied_since_ms;
  bool denied;
  uint8_t dial_step;     // 0 dial now, 1 waiting for PPP, 2 pause before the next APN
  uint8_t apn_index;
  uint8_t apn_tried;
  uint8_t unregistered;  // explicit "not registered" in a row while online
  uint32_t fails;        // failures in a row
  uint32_t tries;        // times the modem was switched on
  uint32_t onlines;      // times PPP came up
  uint32_t drops;        // times a link that was up was lost
};

void modemLinkInit(ModemLink *link, uint32_t now_ms);

ModemLinkOut modemLinkStep(ModemLink *link, const ModemLinkIn &in);

// Something changed that may let the next try work (the SIM was just
// activated): forget the failures in a row and, if the modem is off, try
// again as soon as it has been off for kModemOffMinMs.
void modemLinkRetryNow(ModemLink *link, uint32_t now_ms);

// Off: milliseconds left before the next try; 0 in any other phase.
uint32_t modemLinkRetryInMs(const ModemLink *link, uint32_t now_ms);

// What the display shows of the 2G link: the value of CTRL,NET (NET_MODEM_*
// of protocol.h, same numbers). The reason of the last failed try stays
// shown while the next one runs, until the link is up.
enum class ModemShown : uint8_t {
  Off       = 0, // 2G not used: off in the build, or after a crash
  Starting  = 1, // first try, no answer yet
  Online    = 2, // PPP up
  NoAnswer  = 3, // the modem does not answer
  NoSim     = 4, // no SIM
  PinNeeded = 5, // the SIM asks for a PIN
  Denied    = 6, // the network refuses the SIM (not activated)
  NoNetwork = 7, // no coverage
  NoData    = 8, // registered, but no data
};
constexpr int kModemShownMax = 8;
ModemShown modemLinkShown(bool enabled, const ModemLink *link);

// Bars for a 2G link from AT+CSQ: 0..4, -1 when unknown (99 or not read).
int modemLinkBars(int csq);

const char *modemPhaseName(ModemPhase phase);
const char *modemFaultName(ModemFault fault);

// "+CREG: 0,1" -> 1. kModemRegUnknown when the text is not that answer.
int modemParseCreg(const char *text);
// "+CPIN: READY" -> Ready; "+CPIN: SIM PIN" or "SIM PUK" -> PinNeeded.
ModemSim modemParseCpin(const char *text);

// The clock of the modem, which the mobile network sets (NITZ):
// "+CCLK: \"26/12/22,10:41:07+04\"", local time and its offset in quarters of
// an hour. false when the text is not that, or the date is not plausible: the
// SIM800 starts in 2004 and stays there when the operator sends no time.
bool modemParseCclk(const char *text, uint32_t *epoch_utc, int *quarters);

// How long to the next reading of that clock, as the current firmware: 2 min
// without a time zone, one day with it (summer time comes and goes). An
// offset of 0 does not count as one: operators send it when they do not fill
// it in (Movistar, bench, 2026-08-31).
constexpr uint32_t kModemClockRetryMs   = 2 * 60 * 1000;
constexpr uint32_t kModemClockRefreshMs = 24 * 60 * 60 * 1000;
uint32_t modemClockNextMs(bool valid, int quarters);
