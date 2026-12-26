#include "disp_service.h"

void DispServiceData::reset()
{
  for (Slot &s : slot_) {
    s = Slot{false, 0, 0, 0};
  }
}

void DispServiceData::apply(const ServiceReport &r)
{
  for (uint8_t i = 0; i < r.n && i < SVC_COUNT; i++) {
    const ServiceEntry &e = r.entry[i];
    if (e.id >= SVC_COUNT) {
      continue;
    }
    slot_[e.id] = Slot{true, e.hours, e.thresholdH, e.lifeH};
    // The board resets the hours since service to zero when it writes the
    // service down, and reports at once.
    if (done_ == Done::Waiting && e.id == done_id_ && e.hours == 0) {
      done_ = Done::Recorded;
    }
  }
}

bool DispServiceData::hasData() const
{
  for (const Slot &s : slot_) {
    if (s.known) {
      return true;
    }
  }
  return false;
}

bool DispServiceData::get(uint8_t id, uint32_t *hours, uint32_t *threshold_h) const
{
  if (id >= SVC_COUNT || !slot_[id].known) {
    return false;
  }
  if (hours != nullptr) {
    *hours = slot_[id].hours;
  }
  if (threshold_h != nullptr) {
    *threshold_h = slot_[id].threshold_h;
  }
  return true;
}

uint32_t DispServiceData::lifeHours(uint8_t id) const
{
  return (id < SVC_COUNT && slot_[id].known) ? slot_[id].life_h : 0;
}

uint32_t DispServiceData::servicedAtHours(uint8_t id) const
{
  if (id >= SVC_COUNT || !slot_[id].known || slot_[id].life_h < slot_[id].hours) {
    return 0;
  }
  return slot_[id].life_h - slot_[id].hours;
}

bool DispServiceData::isDue(uint8_t id) const
{
  return id < SVC_COUNT && slot_[id].known && slot_[id].threshold_h != 0 &&
         slot_[id].hours >= slot_[id].threshold_h;
}

uint32_t DispServiceData::dueMask() const
{
  uint32_t m = 0;
  for (uint8_t i = 0; i < SVC_COUNT; i++) {
    if (isDue(i)) {
      m |= 1u << i;
    }
  }
  return m;
}

bool DispServiceData::startDone(uint8_t id, uint32_t now_ms)
{
  if (done_ == Done::Waiting || id >= SVC_COUNT || !slot_[id].known) {
    return false;
  }
  done_    = Done::Waiting;
  done_id_ = id;
  done_ms_ = now_ms;
  return true;
}

void DispServiceData::poll(uint32_t now_ms)
{
  if (done_ == Done::Waiting && now_ms - done_ms_ >= kDoneTimeoutMs) {
    done_ = Done::NotRecorded;
  }
}

void DispServiceData::acknowledgeDone()
{
  if (done_ != Done::Waiting) {
    done_ = Done::Idle;
  }
}

bool DispServiceReminder::shouldWarn(bool enabled, uint32_t due_mask, uint32_t now_s) const
{
  if (!enabled || due_mask == 0) {
    return false;
  }
  if (!snoozed_) {
    return true;
  }
  if ((due_mask & ~snoozed_mask_) != 0) {
    return true; // something new the operator has not seen
  }
  // Wrapping subtraction: right also when now_s goes round.
  return static_cast<uint32_t>(now_s - snooze_until_) < 0x80000000u;
}

void DispServiceReminder::snooze(uint32_t due_mask, uint32_t now_s)
{
  snoozed_      = true;
  snooze_until_ = now_s + kDispServiceSnoozeS;
  snoozed_mask_ = due_mask;
}

void DispServiceReminder::clear()
{
  snoozed_      = false;
  snooze_until_ = 0;
  snoozed_mask_ = 0;
}
