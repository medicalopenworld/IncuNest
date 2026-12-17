#include "ui/baby_identity.h"

#include <cstdio>
#include <cstring>

#include "disp_profile.h"
#include "disp_wizard.h"
#include "esp_timer.h"

#include "protocol/CommTask.h"

namespace {

struct Entry {
  uint32_t seq; // 0: free
  char name[kDispBabyNameLen];
  unsigned gest_weeks;
  bool age_known;
  unsigned age_days;
  uint32_t age_at_s; // when the age was told, seconds since start
};

Entry s_entries[kDispBabyActiveMax] = {};
uint32_t s_list_seen = 0; // count of the last CTRL,PROFILE_LIST taken in

// Asking for the list by itself: for a baby in charge without a name here.
constexpr uint32_t kAskEveryMs = 10000;
constexpr int kAskMax          = 3;
uint32_t s_ask_seq  = 0; // the baby asked about
int s_asks          = 0;
uint32_t s_ask_next = 0;

// Seconds since start: milliseconds in 32 bits would wrap in 49 days, less
// than a long stay.
uint32_t now_s()
{
  return static_cast<uint32_t>(esp_timer_get_time() / 1000000);
}

Entry *find(uint32_t seq)
{
  if (seq == 0) {
    return nullptr;
  }
  for (Entry &e : s_entries) {
    if (e.seq == seq) {
      return &e;
    }
  }
  return nullptr;
}

Entry *find_or_make(uint32_t seq)
{
  Entry *e = find(seq);
  if (e != nullptr) {
    return e;
  }
  for (Entry &f : s_entries) {
    if (f.seq == 0) {
      f     = Entry{};
      f.seq = seq;
      return &f;
    }
  }
  // Full of babies the last list did not confirm: the oldest note gives way.
  s_entries[0]     = Entry{};
  s_entries[0].seq = seq;
  return &s_entries[0];
}

void take_list(const DispProfileList &list)
{
  // The list is the whole truth about who is active: who is not in it is
  // forgotten, who is in it keeps the age noted here.
  Entry next[kDispBabyActiveMax] = {};
  for (int i = 0; i < list.n && i < kDispBabyActiveMax; i++) {
    const DispBabyActive &b = list.b[i];
    if (const Entry *old = find(b.seq)) {
      next[i] = *old;
    }
    next[i].seq        = b.seq;
    next[i].gest_weeks = b.gest_weeks;
    snprintf(next[i].name, sizeof(next[i].name), "%s", b.name);
  }
  memcpy(s_entries, next, sizeof(s_entries));
}

} // namespace

void BabyIdentity_Refresh(const UiFrame &frame)
{
  DispProfileReplies r{};
  Communication_ProfileReplies(&r);
  if (r.list_seq != s_list_seen) {
    s_list_seen = r.list_seq;
    static DispProfileList list; // names: not on the stack of the task
    Communication_ProfileList(&list);
    take_list(list);
  }

  // A baby in charge without a name here (the display restarted with a
  // therapy running): the list is asked for, a few times.
  const uint32_t live = frame.state_live ? dispLiveBaby(frame.snap->state) : 0;
  if (live == 0 || find(live) != nullptr) {
    s_ask_seq = 0;
    return;
  }
  if (live != s_ask_seq) {
    s_ask_seq  = live;
    s_asks     = 0;
    s_ask_next = frame.now_ms;
  }
  if (s_asks < kAskMax && static_cast<int32_t>(frame.now_ms - s_ask_next) >= 0) {
    char line[32];
    if (dispBuildProfileListReq(line, sizeof(line)) > 0 && Communication_SendProfileOrder(line)) {
      s_asks++;
      s_ask_next = frame.now_ms + kAskEveryMs;
    }
  }
}

void BabyIdentity_Note(uint32_t seq, const char *name, unsigned gest_weeks)
{
  if (seq == 0 || name == nullptr || name[0] == '\0') {
    return;
  }
  Entry *e      = find_or_make(seq);
  e->gest_weeks = gest_weeks;
  snprintf(e->name, sizeof(e->name), "%s", name);
}

void BabyIdentity_NoteAge(uint32_t seq, unsigned age_days)
{
  if (seq == 0) {
    return;
  }
  Entry *e     = find_or_make(seq);
  e->age_known = true;
  e->age_days  = age_days;
  e->age_at_s  = now_s();
}

void BabyIdentity_Forget(uint32_t seq)
{
  if (Entry *e = find(seq)) {
    *e = Entry{};
  }
}

bool BabyIdentity_Get(uint32_t seq, char *name, size_t name_len, char *detail, size_t detail_len)
{
  const Entry *e = find(seq);
  if (e == nullptr || e->name[0] == '\0') {
    return false;
  }
  if (name != nullptr && name_len > 0) {
    snprintf(name, name_len, "%s", e->name);
  }
  if (detail != nullptr && detail_len > 0) {
    const DispBabyAge age = dispBabyAge(e->age_known, e->age_days, now_s() - e->age_at_s);
    dispFmtBabyDetail(e->gest_weeks, age, UiRoot_Text(STR_PATIENT_AGE_FMT),
                      UiRoot_Text(STR_PATIENT_GEST_ONLY_FMT),
                      UiRoot_Text(STR_PATIENT_DAYS_ONLY_FMT), detail, detail_len);
  }
  return true;
}
