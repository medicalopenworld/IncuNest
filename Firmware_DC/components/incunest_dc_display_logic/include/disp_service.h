/*
 * Service by hours of use, as the board counts it (CTRL,SERVICE, see
 * service_hours_proto.h), on the display (stage D6). Pure logic, after
 * modules/service/service_state of the current display.
 *
 * The display counts no hours and decides no threshold: the board owns both.
 * Here only what it last said is kept, and WHEN to remind is decided. It is
 * not an alarm: no AlarmId, no buzzer.
 *
 *   DispServiceData      what the board reported, and the DONE order that
 *                        waits for the board to confirm it. Lives with the
 *                        link task.
 *   DispServiceReminder  LATER of the reminder. Lives with the screens, in
 *                        RAM only: a restart of the display forgets it and
 *                        the reminder comes back (accepted, as in the current
 *                        display, not to write flash for a soft reminder).
 */
#pragma once

#include <cstdint>

#include "service_hours_proto.h"

// How long LATER lasts (24 h, SERVICE_SNOOZE_SECS of the current display).
inline constexpr uint32_t kDispServiceSnoozeS = 24u * 3600u;

class DispServiceData {
public:
  // The board answers HMI,SERVICE_DONE with a CTRL,SERVICE, at once, only if
  // it could write the service down; if it could not it says nothing.
  static constexpr uint32_t kDoneTimeoutMs = 3000;

  enum class Done : uint8_t {
    Idle,
    Waiting,     // HMI,SERVICE_DONE sent, no report yet
    Recorded,    // a report came with the hours of that actuator at zero
    NotRecorded, // kDoneTimeoutMs without it
  };

  // Forgets the hours (start, link lost). A DONE that waits goes on to its
  // timeout.
  void reset();

  // A report already validated by service_proto_parse_report(). Only the
  // actuators it carries are updated.
  void apply(const ServiceReport &r);

  bool hasData() const;
  // false for an id that does not exist or of which nothing came yet.
  bool get(uint8_t id, uint32_t *hours, uint32_t *threshold_h) const;
  // The hours of the whole life of the actuator, which a service does not
  // set to zero (finding PRB-95). 0 for an actuator of which nothing came.
  uint32_t lifeHours(uint8_t id) const;
  // At how many hours of its life the last service was noted: life - hours.
  uint32_t servicedAtHours(uint8_t id) const;
  // Due: hours >= threshold; a threshold of 0 never is.
  bool isDue(uint8_t id) const;
  uint32_t dueMask() const; // bit i: actuator i

  // DONE of one actuator. false, and nothing changes, while another waits or
  // for an actuator the board said nothing of.
  bool startDone(uint8_t id, uint32_t now_ms);
  void poll(uint32_t now_ms);
  Done done() const { return done_; }
  uint8_t doneId() const { return done_id_; }
  // The screen told the operator the outcome: back to Idle (not while Waiting).
  void acknowledgeDone();

private:
  struct Slot {
    bool known;
    uint32_t hours;
    uint32_t threshold_h;
    uint32_t life_h;
  };
  Slot slot_[SVC_COUNT] = {};
  Done done_            = Done::Idle;
  uint8_t done_id_      = 0;
  uint32_t done_ms_     = 0;
};

class DispServiceReminder {
public:
  // Whether the reminder opens by itself now: enabled, something due, and no
  // LATER that covers it. An actuator that falls due AFTER the LATER breaks
  // it: the operator has not seen that one. now_s is a monotonic clock in
  // seconds, not the epoch: it does not depend on having the time.
  bool shouldWarn(bool enabled, uint32_t due_mask, uint32_t now_s) const;
  // LATER: quiet for kDispServiceSnoozeS about what is due now.
  void snooze(uint32_t due_mask, uint32_t now_s);
  // The SERVICE REMINDER switch changed: an old LATER is not carried over.
  void clear();

private:
  bool snoozed_          = false;
  uint32_t snooze_until_ = 0;
  uint32_t snoozed_mask_ = 0;
};
