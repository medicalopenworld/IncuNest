/*
 * What the motherBoard understands of the lines of the Display_HMI, and what
 * it does with the periodic command line: step A3 of E1.2.
 *
 * Pure logic, tested on a PC. It mirrors the current firmware:
 *   - Firmware/motherBoard/src/tasks/CommTask.cpp, parse_line();
 *   - Firmware/motherBoard/src/main.cpp, Communication_Receiver(), minus what
 *     moves an actuator (PID, heater, humidifier, lamp, fans), which waits for
 *     block B. What would be applied is computed and kept, and the settings
 *     the current firmware stores on a command are stored the same way.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "kv_store.h"
#include "settings.h"

// ActuationMode of the current firmware (main.h).
namespace actuation {
constexpr int kOff            = 0;
constexpr int kTemperature    = 1;
constexpr int kHumidity       = 2;
constexpr int kTempAndHumidity = 3;
} // namespace actuation

// Periodic command line of the display:
// HMI,act,skinE,mode,air,skin,hum,photo,mute,lang[,photoMin]
struct HmiCommand {
  int actuation;
  int skinModeEnabled;
  int controlMode;
  double desiredAirTemperature;
  double desiredSkinTemperature;
  double desiredHumidity;
  int phototherapyMode;
  int muteAlarm;
  int language;
  int photoMinutesRemaining; // optional field; 0 when absent
};

enum class HmiLine {
  Noise,       // does not start with "HMI,": log output of the display, not protocol
  Command,     // the periodic command line
  UiReady,     // HMI,UI_READY: the display has just started
  ReqState,    // HMI,REQ,STATE
  Heartbeat,   // HMI,HB,<n>: n counts the loops of the display's interface
  Boot,        // HMI,BOOT,lastReset,bootCount
  RestartAck,  // HMI,RESTART_ACK
  RtcTime,     // HMI,RTC_TIME,epoch,tzq,tzsrc
  SetTime,     // HMI,SET_TIME,y,mo,d,h,mi,tzq
  ServiceReq,  // HMI,SERVICE_REQ
  ServiceDone, // HMI,SERVICE_DONE,id
  Wifi,        // HMI,WIFI,ssid,password: carries a secret, never logged
  // Alarms (hmi_alarms.h).
  AlmSilence,    // HMI,ALM_SILENCE,id,on
  AlmReset,      // HMI,ALM_RESET,id
  AlmTest,       // HMI,ALM_TEST
  AlmHistoryReq, // HMI,ALM_HISTORY_REQ
  AlmDescReq,    // HMI,ALM_DESC_REQ,id
  // Baby profiles (step C2): HMI,PROFILE_* and HMI,WEIGHT_HISTORY_REQ. They
  // carry personal data (a baby's name): never logged whole.
  Profile,
  Other,       // a message of a later stage (factory test...)
};

HmiLine hmiClassify(const char *line);

// HMI,HB,<n>, n a decimal of 32 bits. false for anything else.
bool hmiParseHeartbeat(const char *line, uint32_t *n);

// Whether a line of the display proves that its interface is alive (stage D2,
// IEC 60601-2-19 201.12.2.101). A display whose interface hangs may still
// send lines: its communication task keeps going. So a heartbeat counts only
// when its loop count has moved since the last one.
//
// And once the display beats, nothing but its heartbeat counts (finding
// PRB-124). Its communication task sends other lines by itself, whatever its
// interface does: HMI,REQ,STATE every second while it has no state of the
// board, the language, the requests of the service hours. Counted as life,
// they hid from the board a display that could show nothing. A display that
// beats and then stops, to ask for the state instead, has lost what the board
// tells it: the board must say so too.
//
// Until the first heartbeat any line counts, as before: the display is
// starting. HMI,BOOT is that start, and puts the watch back there.
class HmiAliveWatch {
 public:
  bool counts(HmiLine kind, const char *line)
  {
    if (kind == HmiLine::Boot) {
      beating_ = false;
      known_   = false;
      return true;
    }
    if (kind == HmiLine::UiReady) {
      // Sent once, by a display whose screens are up: its heartbeats follow.
      beating_ = true;
      known_   = false;
      return true;
    }
    if (kind != HmiLine::Heartbeat) {
      return !beating_;
    }
    uint32_t n = 0;
    if (!hmiParseHeartbeat(line, &n)) {
      return false;
    }
    const bool moved = !known_ || n != last_;
    known_           = true;
    last_            = n;
    beating_         = true;
    return moved;
  }

 private:
  bool beating_  = false; // the display sends heartbeats: only they count
  bool known_    = false;
  uint32_t last_ = 0;
};

// Parses a command line. false, and *out untouched, unless the line holds
// exactly the ten fields the display sends, each one a plain number in its
// range: act 0..3, skinE and mode 0/1, the three set points 0..100, photo
// 0/1, mute 0, language 0..255 and photoMin 0..600 (findings PRB-122, PRB-123
// and PRB-136). The current firmware takes nine fields or more with sscanf,
// whatever comes after and whatever their value.
bool hmiParseCommand(const char *line, HmiCommand *out);

// HMI,BOOT,<lastReset>,<bootCount>.
bool hmiParseBoot(const char *line, int *last_reset, int *boot_count);

// HMI,SET_TIME,y,mo,d,h,mi,tzq: the local time the operator typed and the
// time zone picked with it, in quarters of an hour east of UTC (finding
// PRB-93). *epoch_utc is the real UTC instant: the local time less the zone.
// The current firmware has no zone in this order and keeps the local time as
// if it were UTC. Six fields and nothing else, each a plain number; the line
// of five fields of before is refused.
bool hmiParseSetTime(const char *line, uint32_t *epoch_utc, int *tz_quarters);

// Copies the message name of a line ("HMI,PROFILE_NEW") into out, without its
// fields: what is safe to log or show of a line not handled yet, since some
// carry personal data (a baby's name) or secrets. Returns its length.
size_t hmiLineTag(const char *line, char *out, size_t len);

// Values of the last command already written to NVS, so that a command
// repeated every second does not rewrite them (NVS would skip an identical
// value anyway; this also keeps the count of writes meaningful). -1: none yet.
struct HmiPersisted {
  int actuation = -1;
  int phototherapy = -1;
  // A write of one of them failed: what is stored is not what was ordered
  // (finding PRB-128). hmiStorePending() tries again.
  bool retry = false;
};

struct HmiApplyResult {
  bool actuationTurnedOn; // OFF -> ON: the current firmware restarts the alarm window
  bool modeChanged;
  bool setpointChanged;   // temperature set point changed, and stored
  bool humidityChanged;   // humidity set point changed, and stored
  bool languageChanged;
  // A set point outside its range was ignored (the previous one stays, or the
  // default of the mode if the previous one belonged to the other mode): the
  // temperature outside the window of the mode in use (settingsSetpointInRange:
  // 30 to 39 in air, 35 to 37.5 in skin), the one the board also enforces when
  // it loads the stored value at boot, or the humidity outside 0..100 %. The line has no checksum, so one wrong digit (36.5 ->
  // 96.5) must not reach the heater loop, the deviation alarms or the NVS.
  bool setpointRejected;
  bool humidityRejected;
};

// Communication_Receiver() for one valid command, on the applied state s:
// actuation, control mode, which loops would run, their set points, the
// requested phototherapy and the language. Stores, as the current firmware:
// mb_state/actuation and mb_state/photo_active (u8), mb_cfg/ctrl_mode (u8) when
// it changes, mb_cfg/ctrl_temp (float) when it changes and temperature control
// is on, mb_cfg/ctrl_hum (u8) when it changes and humidity control is on. The
// language is not stored (as today). temperature_blocked: a critical wiring
// alarm keeps temperature control off (none until A5).
HmiApplyResult hmiApplyCommand(const HmiCommand &cmd, bool temperature_blocked, DeviceSettings *s,
                               HmiPersisted *persisted, KvStore &kv);

// Tries again the writes of the orders that failed (finding PRB-128), from the
// applied state. Nothing is written unless a write of this session failed.
// true when nothing is left to store. Called once a second by the link task.
bool hmiStorePending(const DeviceSettings &s, HmiPersisted *persisted, KvStore &kv);

// Whether this start left a therapy interrupted (finding PRB-78): a cold start
// (power-on or brown-out), which resumes nothing, with a control or the
// phototherapy stored as ordered. The unit then tells it with
// ALARM_THERAPY_INTERRUPTED. photo_dropped: SettingsLoadReport's
// photoDroppedOnColdBoot.
bool hmiTherapyInterrupted(const DeviceSettings &s, bool restore_state, bool photo_dropped);

// The notice of an interrupted therapy is over (reset by hand, or a therapy
// ordered on): what is stored becomes what this session has ordered, nothing
// if there was no order, so that the next cold start does not tell it again.
// Until then the store keeps the order of before: a second cut of the supply
// before anybody saw the notice gives the notice again.
void hmiStoreSessionOrder(const HmiCommand &last, DeviceSettings *s, HmiPersisted *persisted,
                          KvStore &kv);

// The block of the temperature control, looked at again without a new order.
// hmiApplyCommand() decides it when an order comes. The display of the current
// firmware repeats its order every second, so there the control comes back
// within a second of the alarm ending. The display of IncuNest-DC only sends
// an order when the operator touches something (DIF-24): an order received
// during a blocking alarm left the control off for good, with the display
// showing it on and no deviation alarm (finding A-01 of the audit of
// 2026-12-26). Called every cycle of the link task with the last order. When
// the control comes back it takes the set point of that order, as a repeated
// order would. It looks at that order and never at the stored one: after a
// cold start nothing goes on until the display orders it. Returns true if the
// temperature control changed.
bool hmiReviewTemperatureBlock(const HmiCommand &last, bool temperature_blocked, DeviceSettings *s,
                               KvStore &kv);

// What the board echoes in CTRL,STATE before the first command of the
// display when nothing is resumed: everything off, in the stored control mode
// (finding PRB-89). The current firmware, and this one until block 2, echoed air
// mode whatever was stored: the display builds each of its commands from the
// state the board reports, so its first command came back in air mode and the
// board stored air over a stored skin mode.
// It also carries the stored set points (finding PRB-139): the display of
// IncuNest-DC keeps none, and proposes what the board reports. Without them
// it proposed its minimum after every power-up, where the current firmware
// proposes the set point last used.
HmiCommand hmiColdStartCommand(const DeviceSettings &s);

// After a reset that restores the therapy (settingsRestoreAfterReset), the
// command the unit goes on with until the display sends its own: temperature
// control in the stored mode with the stored set point. The current firmware
// restarts its loops there (initHardware.cpp:1058-1084) but echoes "off" until
// the first command; the display adopts every CTRL,STATE, so that echo can
// switch the order off at the display and, with its next command, in the
// board. Here the echo is the resumed order. Humidity (B3) is not resumed in
// this stage; the phototherapy (B4) is resumed by the caller, with its timer.
// Returns false when nothing is resumed.
bool hmiResumeCommand(const DeviceSettings &s, HmiCommand *out);

// The actuation really running at start-up, to start the communication task
// with: kTemperature when the temperature control is resumed, else kOff
// (cold start, a reset that does not restore, or humidity alone, which is
// not resumed). Not the stored actuation: hmiApplyCommand() opens the 30 min
// stabilisation window on a change from off, and a first command that comes
// already on after a cold start must open it (IEC 60601-2-19, 201.15.4.2.1
// dd and ee: the deviation alarms apply once steady temperature is reached;
// second review of PR #62).
int hmiResumedActuation(const DeviceSettings &s);

// Fields of CTRL,STATE, in the order of PROTOCOL.md v2.6.0.
struct HmiStateFields {
  int actuation;
  int controlMode;
  double airSetpoint;
  double skinSetpoint;
  double humiditySetpoint;
  int phototherapy;
  int audioSilenced;
  long serialNumber;
  int hwNumber;
  char hwRevision;
  const char *fwVersion;
  int alarmCount;
  int skinModeEnabled;
  int commStatus;
  double photoTimeRemaining;
  int language;
  int skinProbeState;
  unsigned alarmBitmask;
  unsigned silencedBitmask;
  int alarmTest;
  int silenceLeftS;
  int linkBars;
  unsigned latchedBitmask;
  unsigned activeSeq; // the baby in charge (step C2), 0 if nobody is
};

// Writes the CTRL,STATE line with its '\n', 24 fields. The last one is the baby
// in charge: the display checks its own baby against it, and takes 0 as
// "nobody", so it must be the real value from the first line on. Returns the
// length, 0 if it does not fit.
size_t hmiFormatState(char *buf, size_t len, const HmiStateFields &f);

// Writes "CTRL,NET,<modem>\n", the 2G link as the display shows it
// (NET_MODEM_* of protocol.h). Returns the length, 0 if it does not fit.
size_t hmiFormatNet(char *buf, size_t len, int modem);

// --- CTRL,BATT: the battery gauge (block B5) ---------------------------------
//
// `report` is battery_gauge_pack(): state in bits 16..23, bars in 8..15 and
// percentage in 0..7. Sent only with PROTO_BATT_ENABLED (protocol.h), which
// is 0 today.

// What was last sent. Start with {}.
struct HmiBattSent {
  uint32_t report;
  uint32_t ms;
  bool once;
};

// true if a line must go out now: never while the state is unknown (no
// charger: the display draws no indicator); at once if the state or the bars
// changed (a point of percentage up or down is not worth a line); when the
// display asks for the state; and every PROTO_BATT_PERIOD_MS otherwise.
bool hmiBattDue(const HmiBattSent &sent, uint32_t report, bool state_requested, uint32_t now_ms);

// Writes "CTRL,BATT,<state>,<bars>,<percent>\n". Returns the length, 0 if it
// does not fit.
size_t hmiFormatBatt(char *buf, size_t len, uint32_t report);
