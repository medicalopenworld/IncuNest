#include "baby_session.h"

#include <cstdio>

#include "nte_table.h"

BabySession::BabySession(BabyStore &store, SendFn send)
    : store_(store), send_(send),
      photo_{false, 0, 0, &BabyStore::addPhototherapyMinutes},
      thermo_{false, 0, 0, &BabyStore::addThermoMinutes},
      humidity_{false, 0, 0, &BabyStore::addHumidityMinutes}
{
  resp_[0] = '\0';
}

void BabySession::begin(bool anyTherapyOn)
{
  anyTherapy_ = anyTherapyOn;
}

void BabySession::forget()
{
  wizardSeq_          = 0;
  wizardGrams_        = 0;
  choicePending_      = false;
  photo_.creditSeq    = 0;
  thermo_.creditSeq   = 0;
  humidity_.creditSeq = 0;
  endWatch();
  outWithMotherSeq_ = 0;
}

// --- the baby in charge --------------------------------------------------------

void BabySession::onCommand(bool anyTherapyNow)
{
  if (!anyTherapyNow) {
    if (anyTherapy_) {
      store_.setActiveSeq(0);
      // A choice that was never applied does not wait for the next start.
      choicePending_ = false;
    }
  } else if (choicePending_ && (!anyTherapy_ || store_.activeSeq() == 0)) {
    // The choice of the assistant (a baby, or nobody) takes charge when a
    // therapy starts. With one already running, only while nobody is in
    // charge: a baby chosen or registered meanwhile never takes a therapy
    // away from the baby it runs for.
    store_.setActiveSeq(wizardSeq_);
    choicePending_ = false;
  }
  anyTherapy_ = anyTherapyNow;
}

// --- minutes of therapy ----------------------------------------------------------

// Credits the whole minutes gone by and moves the start forward by them: the
// rest under a minute is kept, so repeated flushes never round it away.
void BabySession::flush(Accumulator &a, uint32_t nowMs)
{
  if (a.creditSeq == 0) {
    return;
  }
  const uint32_t minutes = static_cast<uint32_t>(nowMs - a.sinceMs) / 60000u;
  if (minutes == 0) {
    return;
  }
  if ((store_.*a.commit)(a.creditSeq, minutes)) {
    minutesCredited_ += minutes;
  } else {
    minutesLost_ += minutes; // the baby is no longer in a slot
  }
  a.sinceMs += minutes * 60000u;
}

void BabySession::update(Accumulator &a, bool on, uint32_t nowMs)
{
  const uint32_t inCharge = store_.activeSeq();
  if (on && !a.wasOn) {
    a.creditSeq = inCharge;
    a.sinceMs   = nowMs;
  } else if (!on && a.wasOn) {
    flush(a, nowMs);
    a.creditSeq = 0;
  } else if (on && a.creditSeq != inCharge) {
    // The baby in charge changed while the therapy runs (it was running for
    // nobody and a baby was identified, or the baby left): what is due goes
    // to who it was for, and the count starts again for who is in charge now.
    flush(a, nowMs);
    a.creditSeq = inCharge;
    a.sinceMs   = nowMs;
  } else if (on && static_cast<uint32_t>(nowMs - a.sinceMs) >= kBabyTherapyFlushMs) {
    flush(a, nowMs);
  }
  a.wasOn = on;
}

void BabySession::account(bool photoExposure, bool thermoOn, bool humidityOn, uint32_t nowMs)
{
  // Who the temperature control ran for: update() forgets it on the edge to
  // off, and by then nobody is in charge if it was the last therapy.
  const bool thermoWasOn    = thermo_.wasOn;
  const uint32_t thermoBaby = thermo_.wasOn ? thermo_.creditSeq : 0;
  update(photo_, photoExposure, nowMs);
  update(thermo_, thermoOn, nowMs);
  update(humidity_, humidityOn, nowMs);
  watchControlOff(thermoOn, thermoWasOn, thermoBaby, nowMs);
}

// --- the temperature control off with a registered baby ---------------------------

void BabySession::endWatch()
{
  watchSeq_ = 0;
  watchDue_ = false;
}

void BabySession::watchControlOff(bool thermoOn, bool thermoWasOn, uint32_t thermoBaby,
                                  uint32_t nowMs)
{
  if (thermoOn) {
    // The control runs, for this baby, another or nobody: nothing to tell,
    // and an outing noted while it runs is not one that explains it off.
    endWatch();
    outWithMotherSeq_ = 0;
    return;
  }
  if (thermoWasOn) {
    if (thermoBaby != 0 && thermoBaby != outWithMotherSeq_) {
      watchSeq_     = thermoBaby;
      watchSinceMs_ = nowMs;
      watchDue_     = false;
    }
    outWithMotherSeq_ = 0;
  }
  if (watchSeq_ == 0) {
    return;
  }
  if (store_.findBySeq(watchSeq_) == nullptr) {
    endWatch(); // discharged, or its profile is gone
    return;
  }
  // Once due it stays due: the difference wraps after 49 days.
  if (!watchDue_ && static_cast<uint32_t>(nowMs - watchSinceMs_) >= kBabyControlOffDelayMs) {
    watchDue_ = true;
  }
}

// --- the messages of the assistant ------------------------------------------------

void BabySession::sendAck(uint32_t seq)
{
  snprintf(resp_, sizeof(resp_), "CTRL,PROFILE_ACK,%lu\n", static_cast<unsigned long>(seq));
  send_(resp_);
}

// CTRL,PROFILE_RANGE for the assistant in progress: the neutral thermal range
// for the weight just answered, when the weight and the age are both known.
void BabySession::sendRange(uint32_t seq, bool ageKnown, uint16_t ageDays)
{
  const BabyProfile *p = store_.findBySeq(seq);
  NteRange r           = {-1.0f, -1.0f, -1.0f, true};
  if (p != nullptr && wizardGrams_ > 0 && ageKnown) {
    r = calculateNteRange(wizardGrams_, p->gestWeeks, ageDays);
  }
  if (baby_proto_build_range(resp_, sizeof(resp_), seq, ageKnown, ageDays, &r) > 0) {
    send_(resp_);
  }
}

BabyLineResult BabySession::handleLine(const char *line)
{
  BabyLineResult res = {BABY_MSG_NONE, 0, false, false, false};
  BabyProtoMsg m;
  if (baby_proto_parse(line, &m) == BABY_MSG_NONE) {
    return res; // malformed: dropped whole, never used in part
  }
  res.type = m.type;
  res.seq  = m.seq;

  switch (m.type) {
  case BABY_MSG_LIST_REQ: {
    BabyProfile slots[BABY_ACTIVE_SLOTS];
    store_.getSlots(slots);
    res.ok = baby_proto_build_list(resp_, sizeof(resp_), slots) > 0;
    if (res.ok) {
      send_(resp_);
      res.answered = true;
    }
    break;
  }
  case BABY_MSG_NEW: {
    const uint32_t seq = store_.createProfile(m.name, m.gestWeeks);
    if (seq != 0) {
      wizardSeq_     = seq;
      wizardGrams_   = 0;
      choicePending_ = true;
    }
    res.seq = seq;
    res.ok  = seq != 0;
    sendAck(seq);
    res.answered = true;
    break;
  }
  case BABY_MSG_SELECT: {
    // seq 0: the assistant chose nobody (its SKIP), so that the next therapy
    // is not credited to the baby of an earlier assistant. Answered with
    // ACK 0, as a refusal is: the display knows what it asked.
    res.ok = m.seq == 0 || store_.findBySeq(m.seq) != nullptr;
    if (res.ok) {
      wizardSeq_     = m.seq;
      wizardGrams_   = 0;
      choicePending_ = true;
    }
    sendAck(res.ok ? m.seq : 0);
    res.answered = true;
    break;
  }
  case BABY_MSG_WEIGHT: {
    if (!store_.recordWeight(m.seq, m.grams)) {
      break; // unknown seq: no answer
    }
    wizardSeq_       = m.seq;
    wizardGrams_     = m.grams;
    choicePending_   = true;
    uint16_t ageDays = 0;
    const bool ageKnown = store_.deriveAgeDays(m.seq, &ageDays);
    sendRange(m.seq, ageKnown, ageDays);
    res.ok       = true;
    res.answered = true;
    break;
  }
  case BABY_MSG_AGE_MANUAL: {
    if (m.seq != wizardSeq_) {
      break; // an answer out of the flow in progress
    }
    sendRange(m.seq, true, m.ageDays);
    res.ok       = true;
    res.answered = true;
    break;
  }
  case BABY_MSG_DISCHARGE: {
    res.ok         = store_.discharge(m.seq, m.outcome, m.cause);
    res.discharged = res.ok;
    if (res.ok && m.seq == watchSeq_) {
      endWatch();
    }
    if (res.ok && m.seq == wizardSeq_) {
      // The baby of the assistant is gone (finding PRB-82): a choice of it that
      // was waiting must not put a discharged baby in charge of the next
      // therapy. The current firmware keeps it.
      wizardSeq_     = 0;
      wizardGrams_   = 0;
      choicePending_ = false;
    }
    sendAck(res.ok ? m.seq : 0);
    res.answered = true;
    break;
  }
  case BABY_MSG_KANGAROO: {
    // Out with the mother: counted, never archived, and still the baby in
    // charge, so the profile keeps its protection while it is out.
    res.ok = store_.recordKangaroo(m.seq);
    if (res.ok) {
      // Out of the unit: the control off is explained. There is no end of
      // the outing: the watch starts again the next time the control runs
      // for this baby and goes off.
      if (m.seq == watchSeq_) {
        endWatch();
      } else if (thermo_.wasOn && thermo_.creditSeq == m.seq) {
        outWithMotherSeq_ = m.seq;
      }
    }
    sendAck(res.ok ? m.seq : 0);
    res.answered = true;
    break;
  }
  case BABY_MSG_SEX: {
    // No answer: the display sends it after the PROFILE_ACK of a new baby and
    // goes on to the weight, which waits for its own CTRL,PROFILE_RANGE.
    res.ok = store_.setSex(m.seq, m.sex);
    break;
  }
  case BABY_MSG_HISTORY_REQ: {
    uint32_t total   = 0;
    const uint32_t n = store_.readHistoryPage(m.page, kBabyHistoryPageSize, page_, &total);
    res.ok = baby_proto_build_history(resp_, sizeof(resp_), m.page, total, page_, n) > 0;
    if (res.ok) {
      send_(resp_);
      res.answered = true;
    }
    break;
  }
  case BABY_MSG_WEIGHT_HISTORY_REQ: {
    const uint32_t n = store_.readWeightHistory(m.seq, points_, BABY_WEIGHT_HISTORY_MAX_OUT);
    res.ok = baby_proto_build_weight_history(resp_, sizeof(resp_), m.seq, points_, n) > 0;
    if (res.ok) {
      send_(resp_);
      res.answered = true;
    }
    break;
  }
  default:
    break;
  }
  return res;
}
