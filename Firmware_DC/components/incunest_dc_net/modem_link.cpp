// The 2G link of the motherBoard, pure part (E1.4). See modem_link.h.
#include "modem_link.h"

#include "civil_time.h"
#include "modules/util/tz_source.h"

#include <cstring>

namespace {

constexpr const char *kApns[kModemApnCount] = {"onomondo", "TM", "iot.truphone.com"};

bool registered(int stat) { return stat == kModemRegHome || stat == kModemRegRoaming; }

void enter(ModemLink *link, ModemPhase phase, uint32_t now_ms)
{
  link->phase        = phase;
  link->since_ms     = now_ms;
  link->last_do_ms   = now_ms;
  link->denied       = false;
  link->dial_step    = 0;
  link->unregistered = 0;
}

// The try is over: modem off, and a longer wait each time in a row.
ModemLinkOut giveUp(ModemLink *link, ModemFault fault, uint32_t now_ms)
{
  const size_t step = link->fails < kModemBackoffSteps ? link->fails : kModemBackoffSteps - 1;
  link->fault       = fault;
  link->wait_ms     = kModemBackoffMs[step];
  link->fails++;
  link->apn_index = 0;
  link->apn_tried = 0;
  enter(link, ModemPhase::Off, now_ms);
  return {ModemDo::PowerCut, 0};
}

bool due(const ModemLink *link, uint32_t now_ms, uint32_t every_ms)
{
  return now_ms - link->last_do_ms >= every_ms;
}

ModemLinkOut act(ModemLink *link, ModemDo action, uint32_t now_ms)
{
  link->last_do_ms = now_ms;
  return {action, link->apn_index};
}

} // namespace

const char *modemApn(size_t index) { return kApns[index < kModemApnCount ? index : 0]; }

void modemLinkInit(ModemLink *link, uint32_t now_ms)
{
  *link = {};
  enter(link, ModemPhase::Off, now_ms);
  link->wait_ms = kModemOffMinMs;
}

ModemLinkOut modemLinkStep(ModemLink *link, const ModemLinkIn &in)
{
  const uint32_t now     = in.now_ms;
  const uint32_t elapsed = now - link->since_ms;

  switch (link->phase) {
  case ModemPhase::Off:
    if (elapsed >= link->wait_ms && elapsed >= kModemOffMinMs) {
      link->tries++;
      enter(link, ModemPhase::Boot, now);
      return {ModemDo::PowerOn, 0};
    }
    break;

  case ModemPhase::Boot:
    if (in.done == ModemDo::Sync && in.ok) {
      enter(link, ModemPhase::Sim, now);
      return act(link, ModemDo::ReadSim, now);
    }
    if (elapsed >= kModemBootBudgetMs) {
      return giveUp(link, ModemFault::NoAnswer, now);
    }
    if (elapsed >= kModemBootSettleMs && due(link, now, kModemSyncEveryMs)) {
      return act(link, ModemDo::Sync, now);
    }
    break;

  case ModemPhase::Sim:
    if (in.done == ModemDo::ReadSim) {
      if (in.sim == ModemSim::Ready) {
        enter(link, ModemPhase::Network, now);
        return act(link, ModemDo::ReadNetwork, now);
      }
      if (in.sim == ModemSim::PinNeeded) {
        return giveUp(link, ModemFault::PinNeeded, now);
      }
    }
    if (elapsed >= kModemSimBudgetMs) {
      return giveUp(link, ModemFault::NoSim, now);
    }
    if (due(link, now, kModemSimEveryMs)) {
      return act(link, ModemDo::ReadSim, now);
    }
    break;

  case ModemPhase::Network:
    if (in.done == ModemDo::ReadNetwork) {
      if (registered(in.reg_stat)) {
        enter(link, ModemPhase::Dial, now);
        return act(link, ModemDo::Nothing, now);
      }
      if (in.reg_stat == kModemRegDenied) {
        if (!link->denied) {
          link->denied          = true;
          link->denied_since_ms = now;
        } else if (now - link->denied_since_ms >= kModemDeniedBudgetMs) {
          return giveUp(link, ModemFault::Denied, now);
        }
      } else if (in.reg_stat != kModemRegUnknown) {
        link->denied = false; // searching again: the refusal was not the last word
      }
    }
    if (elapsed >= kModemNetBudgetMs) {
      return giveUp(link, link->denied ? ModemFault::Denied : ModemFault::NoNetwork, now);
    }
    if (due(link, now, kModemNetEveryMs)) {
      return act(link, ModemDo::ReadNetwork, now);
    }
    break;

  case ModemPhase::Dial:
    if (link->dial_step == 0) {
      link->dial_step = 1;
      link->since_ms  = now;
      return act(link, ModemDo::Dial, now);
    }
    if (link->dial_step == 1) {
      if (in.ppp_up) {
        link->fault = ModemFault::None;
        link->fails = 0;
        link->onlines++;
        enter(link, ModemPhase::Online, now);
        break;
      }
      const bool refused = in.done == ModemDo::Dial && !in.ok;
      if (refused || elapsed >= kModemDialBudgetMs) {
        link->dial_step = 2;
        link->since_ms  = now;
        return act(link, ModemDo::HangUp, now);
      }
      break;
    }
    // Pause, then the next APN; all of them tried: the try is over.
    if (elapsed >= kModemApnPauseMs) {
      link->apn_tried++;
      if (link->apn_tried >= kModemApnCount) {
        return giveUp(link, ModemFault::NoData, now);
      }
      link->apn_index = static_cast<uint8_t>((link->apn_index + 1) % kModemApnCount);
      link->dial_step = 0;
    }
    break;

  case ModemPhase::Online: {
    bool lost = !in.ppp_up;
    if (in.done == ModemDo::ReadNetwork && in.reg_stat != kModemRegUnknown) {
      link->unregistered = registered(in.reg_stat) ? 0 : static_cast<uint8_t>(link->unregistered + 1);
      lost = lost || link->unregistered >= 2;
    }
    if (lost) {
      // One try more without switching the modem off: the same APN again.
      link->drops++;
      link->apn_tried = 0;
      enter(link, ModemPhase::Network, now);
      return act(link, ModemDo::HangUp, now);
    }
    if (due(link, now, kModemOnlineCheckMs)) {
      return act(link, ModemDo::ReadNetwork, now);
    }
    break;
  }
  }
  return {ModemDo::Nothing, link->apn_index};
}

void modemLinkRetryNow(ModemLink *link, uint32_t now_ms)
{
  (void)now_ms;
  link->fails = 0;
  if (link->phase == ModemPhase::Off) {
    link->wait_ms = 0;
  }
}

uint32_t modemLinkRetryInMs(const ModemLink *link, uint32_t now_ms)
{
  if (link->phase != ModemPhase::Off) {
    return 0;
  }
  const uint32_t elapsed = now_ms - link->since_ms;
  return elapsed >= link->wait_ms ? 0 : link->wait_ms - elapsed;
}

const char *modemPhaseName(ModemPhase phase)
{
  switch (phase) {
  case ModemPhase::Off:     return "off";
  case ModemPhase::Boot:    return "boot";
  case ModemPhase::Sim:     return "sim";
  case ModemPhase::Network: return "network";
  case ModemPhase::Dial:    return "dial";
  case ModemPhase::Online:  return "online";
  }
  return "?";
}

const char *modemFaultName(ModemFault fault)
{
  switch (fault) {
  case ModemFault::None:      return "";
  case ModemFault::NoAnswer:  return "no answer";
  case ModemFault::NoSim:     return "no sim";
  case ModemFault::PinNeeded: return "pin needed";
  case ModemFault::Denied:    return "denied";
  case ModemFault::NoNetwork: return "no network";
  case ModemFault::NoData:    return "no data";
  }
  return "?";
}

int modemParseCreg(const char *text)
{
  const char *p = text != nullptr ? strstr(text, "+CREG:") : nullptr;
  if (p == nullptr) {
    return kModemRegUnknown;
  }
  p = strchr(p, ',');
  if (p == nullptr || p[1] < '0' || p[1] > '9') {
    return kModemRegUnknown;
  }
  return p[1] - '0';
}

bool modemParseCclk(const char *text, uint32_t *epoch_utc, int *quarters)
{
  const char *p = text != nullptr ? strstr(text, "+CCLK:") : nullptr;
  p             = p != nullptr ? strchr(p, '"') : nullptr;
  if (p == nullptr) {
    return false;
  }
  // yy/MM/dd,hh:mm:ss+zz: every digit in its place, or nothing is taken.
  static const char kShape[] = "dd/dd/dd,dd:dd:ddsdd\"";
  int v[7]                   = {};
  size_t n                   = 0;
  ++p;
  for (size_t i = 0; kShape[i] != '\0'; ++i) {
    const char c = p[i];
    if (kShape[i] == 'd') {
      if (c < '0' || c > '9') {
        return false;
      }
      v[n / 2] = v[n / 2] * 10 + (c - '0');
      ++n;
    } else if (kShape[i] == 's' ? (c != '+' && c != '-') : c != kShape[i]) {
      return false;
    }
  }
  const int q = p[17] == '-' ? -v[6] : v[6];
  uint32_t epoch = 0;
  if (q < TZ_QUARTER_MIN || q > TZ_QUARTER_MAX ||
      !civil_to_unix_utc(2000 + v[0], static_cast<unsigned>(v[1]), static_cast<unsigned>(v[2]),
                         static_cast<unsigned>(v[3]), static_cast<unsigned>(v[4]),
                         static_cast<unsigned>(v[5]), q, &epoch)) {
    return false;
  }
  *epoch_utc = epoch;
  *quarters  = q;
  return true;
}

uint32_t modemClockNextMs(bool valid, int quarters)
{
  return (valid && quarters != 0) ? kModemClockRefreshMs : kModemClockRetryMs;
}

ModemSim modemParseCpin(const char *text)
{
  if (text == nullptr || strstr(text, "+CPIN:") == nullptr) {
    return ModemSim::Unknown;
  }
  if (strstr(text, "READY") != nullptr) {
    return ModemSim::Ready;
  }
  if (strstr(text, "SIM PIN") != nullptr || strstr(text, "SIM PUK") != nullptr) {
    return ModemSim::PinNeeded;
  }
  return ModemSim::Unknown;
}

ModemShown modemLinkShown(bool enabled, const ModemLink *link)
{
  if (!enabled || link == nullptr) {
    return ModemShown::Off;
  }
  if (link->phase == ModemPhase::Online) {
    return ModemShown::Online;
  }
  switch (link->fault) {
  case ModemFault::NoAnswer:  return ModemShown::NoAnswer;
  case ModemFault::NoSim:     return ModemShown::NoSim;
  case ModemFault::PinNeeded: return ModemShown::PinNeeded;
  case ModemFault::Denied:    return ModemShown::Denied;
  case ModemFault::NoNetwork: return ModemShown::NoNetwork;
  case ModemFault::NoData:    return ModemShown::NoData;
  case ModemFault::None:      break;
  }
  return ModemShown::Starting;
}

int modemLinkBars(int csq)
{
  // 3GPP TS 27.007: 0 is -113 dBm or less, 31 is -51 dBm or more, 99 unknown.
  if (csq < 0 || csq > 31) {
    return -1;
  }
  if (csq < 2) {
    return 0;
  }
  if (csq < 10) {
    return 1;
  }
  if (csq < 15) {
    return 2;
  }
  if (csq < 20) {
    return 3;
  }
  return 4;
}
