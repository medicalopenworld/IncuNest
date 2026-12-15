#include "disp_wizard.h"

#include <cstdio>
#include <cstring>

#include "disp_command.h"
#include "protocol.h" // SKIN_PROBE_VALID

namespace {

// Bits of the actuation field and the control mode, as disp_command.cpp.
constexpr int kActAny  = 3;
constexpr int kModeSkin = 0;

} // namespace

// --- The set point proposed -------------------------------------------------------

int dispWizardAirSetpoint(int mid_tenths)
{
  if (mid_tenths <= kDispAirMinTenths) {
    return kDispAirMinTenths;
  }
  if (mid_tenths >= kDispAirMaxTenths) {
    return kDispAirMaxTenths;
  }
  // Down to the grid: a value half way between two grid values (an odd tenth,
  // the step being 0.2) goes to the lower one.
  const int steps = (mid_tenths - kDispAirMinTenths) / kDispAirStepTenths;
  return kDispAirMinTenths + steps * kDispAirStepTenths;
}

// --- What runs and for whom ---------------------------------------------------------

bool dispAnyTherapy(const DispState &s)
{
  return (s.actuation & kActAny) != 0 || s.phototherapy != 0;
}

uint32_t dispLiveBaby(const DispState &s)
{
  return dispAnyTherapy(s) ? s.activeSeq : 0;
}

DispWizTarget dispWizardThermalTarget(const DispState &s)
{
  const bool skin = s.controlMode == kModeSkin && s.skinModeEnabled != 0 &&
                    s.skinProbeState == SKIN_PROBE_VALID;
  return skin ? DispWizTarget::Skin : DispWizTarget::Air;
}

// --- Age ------------------------------------------------------------------------------

DispBabyAge dispBabyAge(bool known, unsigned age_days, uint32_t elapsed_s)
{
  DispBabyAge a = {false, 0};
  const uint32_t elapsed_days = elapsed_s / 86400u;
  if (!known || elapsed_days > 365u) {
    return a;
  }
  a.known     = true;
  a.life_days = age_days + static_cast<unsigned>(elapsed_days);
  return a;
}

void dispFmtBabyDetail(unsigned gest_weeks, const DispBabyAge &age, const char *fmt_age,
                       const char *fmt_gest, const char *fmt_days, char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return;
  }
  out[0] = '\0';
  char days[8];
  if (age.life_days > 99u) {
    snprintf(days, sizeof(days), "99+");
  } else {
    snprintf(days, sizeof(days), "%u", age.life_days);
  }
  if (age.known && gest_weeks > 0) {
    const unsigned total = gest_weeks * 7u + age.life_days;
    snprintf(out, len, fmt_age, total / 7u, total % 7u, days);
  } else if (gest_weeks > 0) {
    snprintf(out, len, fmt_gest, gest_weeks);
  } else if (age.known) {
    snprintf(out, len, fmt_days, days);
  }
}

// --- Exit dialog ------------------------------------------------------------------------

uint32_t DispExitWatch::update(bool any_therapy, uint32_t active_seq, bool blocked, uint32_t now_ms)
{
  if (!seen_) {
    // The first state after start-up: whatever runs, runs since now.
    seen_     = true;
    on_       = any_therapy;
    on_since_ = now_ms;
    baby_     = any_therapy ? active_seq : 0;
    return 0;
  }
  uint32_t offer = 0;
  if (any_therapy) {
    if (!on_) {
      on_since_ = now_ms;
    }
    // Followed while a therapy runs: a baby discharged meanwhile is not
    // offered again when it stops.
    baby_ = active_seq;
  } else if (on_) {
    if (static_cast<int32_t>(now_ms - on_since_) >= static_cast<int32_t>(kMinOnMs) && baby_ != 0 &&
        !blocked) {
      offer = baby_;
    }
    baby_ = 0;
  }
  on_ = any_therapy;
  return offer;
}

// --- The wizard ---------------------------------------------------------------------------

void DispWizard::send(const char *line)
{
  if (n_orders_ >= kOrders) {
    return; // never more than three in a run of poll(); see the steps
  }
  snprintf(orders_[n_orders_], kLineMax, "%s", line);
  n_orders_++;
}

bool DispWizard::takeOrder(char *line, size_t len)
{
  if (n_orders_ == 0 || line == nullptr || len == 0) {
    return false;
  }
  snprintf(line, len, "%s", orders_[0]);
  for (int i = 1; i < n_orders_; i++) {
    memcpy(orders_[i - 1], orders_[i], kLineMax);
  }
  n_orders_--;
  return true;
}

DispWizard::Note DispWizard::takeNote()
{
  const Note n = note_;
  note_        = Note::None;
  return n;
}

void DispWizard::arm(const DispWizIn &in, uint32_t wait_ms)
{
  base_     = in.counts;
  deadline_ = in.now_ms + wait_ms;
}

bool DispWizard::due(uint32_t now_ms) const
{
  return static_cast<int32_t>(now_ms - deadline_) >= 0;
}

void DispWizard::askList(const DispWizIn &in)
{
  char line[kLineMax];
  if (dispBuildProfileListReq(line, sizeof(line)) > 0) {
    send(line);
  }
  step_    = Step::LoadingList;
  retries_ = 1;
  arm(in, kListWaitMs);
}

void DispWizard::forgetBaby()
{
  seq_          = 0;
  identified_   = false;
  name_[0]      = '\0';
  gest_         = 0;
  sex_          = kDispSexNotRecorded;
  age_answered_ = false;
  age_days_     = 0;
  range_        = DispProfileRange{0, false, 0, -10, -10, -10, true};
}

void DispWizard::finish(bool proposed)
{
  proposed_ = proposed;
  end_      = End::Start;
  step_     = Step::Closed;
}

void DispWizard::onIdentified()
{
  identified_ = true;
  if (target_ == DispWizTarget::Humidity || target_ == DispWizTarget::Phototherapy) {
    // Only who it is for: no weight, no range, no summary.
    finish(false);
    return;
  }
  step_ = Step::Weight;
}

int DispWizard::proposalTenths() const
{
  return hasRange() ? dispWizardAirSetpoint(range_.mid_tenths) : 0;
}

void DispWizard::open(DispWizTarget target, uint32_t live_seq, const DispWizIn &in)
{
  forgetBaby();
  target_   = target;
  end_      = End::None;
  proposed_ = false;
  note_     = Note::None;
  list_     = DispProfileList{};
  list_ok_  = false;
  live_seq_ = live_seq;
  touched_  = false;
  n_orders_ = 0;

  if (live_seq != 0) {
    // A baby is in charge of a running therapy: it is not asked again. It is
    // selected again so that the board answers the weight for it.
    seq_        = live_seq;
    identified_ = true;
    char line[kLineMax];
    if (dispBuildProfileSelect(line, sizeof(line), live_seq) > 0) {
      send(line);
      touched_ = true;
    }
    step_ = Step::WaitSelectAck;
    arm(in, kAckWaitMs);
    return;
  }
  askList(in);
}

void DispWizard::poll(const DispWizIn &in, const DispProfileList &list,
                      const DispProfileRange &range)
{
  const bool timed_out = due(in.now_ms);
  switch (step_) {
  case Step::LoadingList:
    if (in.counts.list != base_.list) {
      list_    = list;
      list_ok_ = true;
      step_    = Step::Choose;
    } else if (timed_out) {
      if (retries_-- > 0) {
        char line[kLineMax];
        if (dispBuildProfileListReq(line, sizeof(line)) > 0) {
          send(line);
        }
        arm(in, kListWaitMs);
      } else {
        list_    = DispProfileList{};
        list_ok_ = false;
        note_    = Note::ListFailed;
        step_    = Step::Choose;
      }
    }
    break;

  case Step::WaitSelectAck:
    if (in.counts.ack != base_.ack) {
      if (in.counts.ack_value == seq_ && seq_ != 0) {
        onIdentified();
      } else if (in.counts.ack_value == 0) {
        // The baby is not on the board any more.
        note_     = Note::Refused;
        live_seq_ = live_seq_ == seq_ ? 0 : live_seq_;
        forgetBaby();
        askList(in);
      } else {
        base_.ack = in.counts.ack; // the answer to another order: not ours
      }
    } else if (timed_out) {
      note_ = Note::NoBoard;
      forgetBaby();
      askList(in);
    }
    break;

  case Step::WaitNewAck:
    if (in.counts.ack != base_.ack) {
      if (in.counts.ack_value != 0) {
        seq_ = in.counts.ack_value;
        if (sex_ == kDispSexBoy || sex_ == kDispSexGirl) {
          char line[kLineMax];
          if (dispBuildProfileSex(line, sizeof(line), seq_, sex_) > 0) {
            send(line); // the board sends no answer to this one
          }
        }
        onIdentified();
      } else {
        note_ = Note::Refused;
        forgetBaby();
        askList(in);
      }
    } else if (timed_out) {
      // The board may have made the baby all the same: the list says so, and
      // the operator picks it there instead of making it twice.
      note_ = Note::NoBoard;
      forgetBaby();
      askList(in);
    }
    break;

  case Step::WaitRange:
  case Step::WaitRangeAge:
    if (in.counts.range != base_.range) {
      if (range.seq == seq_) {
        range_        = range;
        age_answered_ = range.age_known;
        age_days_     = range.age_days;
        // Without an age the board has no range: the age is asked, once.
        step_ = (!range.age_known && step_ == Step::WaitRange) ? Step::Age : Step::Summary;
      } else {
        base_.range = in.counts.range; // the range of another baby: not ours
      }
    } else if (timed_out) {
      note_ = Note::NoBoard;
      step_ = step_ == Step::WaitRange ? Step::Weight : Step::Age;
    }
    break;

  default:
    break;
  }
}

void DispWizard::pickBaby(int index, const DispWizIn &in)
{
  if (step_ != Step::Choose || index < 0 || index >= list_.n) {
    return;
  }
  forgetBaby();
  const DispBabyActive &b = list_.b[index];
  seq_                    = b.seq;
  gest_                   = b.gest_weeks;
  snprintf(name_, sizeof(name_), "%s", b.name);
  char line[kLineMax];
  if (dispBuildProfileSelect(line, sizeof(line), seq_) == 0) {
    return;
  }
  send(line);
  touched_ = true;
  step_    = Step::WaitSelectAck;
  arm(in, kAckWaitMs);
}

void DispWizard::newBaby()
{
  if (step_ != Step::Choose) {
    return;
  }
  if (!list_ok_) {
    // Without the list of the board it is not known how many are active.
    note_ = Note::NoBoard;
    return;
  }
  if (list_.n >= kDispBabyActiveMax) {
    // The board would make room by archiving another active baby as
    // "unknown", without telling anybody.
    note_ = Note::ThreeActive;
    return;
  }
  forgetBaby();
  step_ = Step::Name;
}

void DispWizard::submitName(const char *text)
{
  if (step_ != Step::Name) {
    return;
  }
  if (!dispReadBabyName(text, name_, sizeof(name_))) {
    name_[0] = '\0';
    note_    = Note::EnterName;
    return;
  }
  step_ = Step::Sex;
}

void DispWizard::pickSex(uint8_t sex)
{
  if (step_ != Step::Sex) {
    return;
  }
  sex_  = sex;
  step_ = Step::Gest;
}

void DispWizard::submitGest(const char *text, const DispWizIn &in)
{
  if (step_ != Step::Gest) {
    return;
  }
  if (!dispReadNumber(text, kDispGestWeeksMin, kDispGestWeeksMax, &gest_)) {
    gest_ = 0;
    note_ = Note::GestRange;
    return;
  }
  char line[kLineMax];
  if (dispBuildProfileNew(line, sizeof(line), name_, gest_) == 0) {
    note_ = Note::EnterName;
    step_ = Step::Name;
    return;
  }
  send(line);
  touched_ = true;
  step_    = Step::WaitNewAck;
  arm(in, kAckWaitMs);
}

void DispWizard::submitWeight(const char *text, const DispWizIn &in)
{
  if (step_ != Step::Weight) {
    return;
  }
  unsigned grams = 0;
  if (!dispReadNumber(text, kDispWeightGMin, kDispWeightGMax, &grams)) {
    note_ = Note::WeightRange;
    return;
  }
  char line[kLineMax];
  if (dispBuildProfileWeight(line, sizeof(line), seq_, grams) == 0) {
    return;
  }
  send(line);
  touched_ = true;
  step_    = Step::WaitRange;
  arm(in, kRangeWaitMs);
}

void DispWizard::noWeight(const DispWizIn &in)
{
  if (step_ != Step::Weight) {
    return;
  }
  char line[kLineMax];
  if (dispBuildProfileWeight(line, sizeof(line), seq_, 0) == 0) {
    return;
  }
  send(line);
  touched_ = true;
  step_    = Step::WaitRange;
  arm(in, kRangeWaitMs);
}

void DispWizard::submitAge(const char *text, const DispWizIn &in)
{
  if (step_ != Step::Age) {
    return;
  }
  unsigned days = 0;
  if (!dispReadNumber(text, 0, kDispAgeDaysMax, &days)) {
    note_ = Note::AgeRange;
    return;
  }
  char line[kLineMax];
  if (dispBuildProfileAgeManual(line, sizeof(line), seq_, days) == 0) {
    return;
  }
  send(line);
  step_ = Step::WaitRangeAge;
  arm(in, kRangeWaitMs);
}

void DispWizard::back()
{
  switch (step_) {
  case Step::Name:
    step_ = Step::Choose;
    break;
  case Step::Sex:
    step_ = Step::Name;
    break;
  case Step::Gest:
    step_ = Step::Sex;
    break;
  case Step::Age:
    step_ = Step::Weight;
    break;
  default:
    break;
  }
}

void DispWizard::skip()
{
  if (step_ == Step::Closed) {
    return;
  }
  if (!identified_) {
    // Nobody: said to the board, so that the therapy is not credited to the
    // baby of an earlier wizard, nor to one half chosen in this one.
    char line[kLineMax];
    if (dispBuildProfileSelect(line, sizeof(line), 0) > 0) {
      send(line);
    }
    forgetBaby();
  }
  finish(false);
}

void DispWizard::apply()
{
  if (step_ != Step::Summary) {
    return;
  }
  finish(target_ == DispWizTarget::Air && hasRange());
}

void DispWizard::cancel()
{
  if (step_ == Step::Closed) {
    return;
  }
  if (touched_) {
    // The board is given back who was in charge (or nobody): the baby of a
    // wizard that was cancelled must not get the next therapy.
    char line[kLineMax];
    if (dispBuildProfileSelect(line, sizeof(line), live_seq_) > 0) {
      send(line);
    }
  }
  forgetBaby();
  proposed_ = false;
  end_      = End::Cancelled;
  step_     = Step::Closed;
}
