// Activation of the unit's Onomondo SIM, pure part (E1.4). See sim_activation.h.
#include "sim_activation.h"

#include <cstdio>
#include <cstring>

namespace {

bool isDigit(char c) { return c >= '0' && c <= '9'; }

void finish(SimAct *act, SimActResult result, const char *detail)
{
  act->result  = result;
  act->pending = SimActRequest::None;
  act->waiting = false;
  snprintf(act->detail, sizeof(act->detail), "%s", detail);
}

} // namespace

bool simIccidFrom(const char *text, char *out, size_t len)
{
  if (out == nullptr || len < kSimIccidMax + 1) {
    return false;
  }
  out[0] = '\0';
  if (text == nullptr) {
    return false;
  }
  for (const char *p = text; *p != '\0';) {
    if (!isDigit(*p)) {
      ++p;
      continue;
    }
    const char *q = p;
    while (isDigit(*q)) {
      ++q;
    }
    const size_t n = static_cast<size_t>(q - p);
    if (n == 19 || n == 20) {
      memcpy(out, p, n);
      out[n] = '\0';
      return true;
    }
    p = q;
  }
  return false;
}

bool simIccidIsOnomondo(const char *iccid)
{
  if (iccid == nullptr || strncmp(iccid, kSimOnomondoPrefix, strlen(kSimOnomondoPrefix)) != 0) {
    return false;
  }
  const size_t n = strlen(iccid);
  if (n != 19 && n != 20) {
    return false;
  }
  for (size_t i = 0; i < n; ++i) {
    if (!isDigit(iccid[i])) {
      return false;
    }
  }
  return true;
}

bool simKeyLooksValid(const char *key)
{
  if (key == nullptr) {
    return false;
  }
  const size_t n = strlen(key);
  if (n < kSimKeyMin || n > kSimKeyMax) {
    return false;
  }
  for (size_t i = 0; i < n; ++i) {
    if (key[i] <= 0x20 || key[i] >= 0x7f) {
      return false;
    }
  }
  return true;
}

bool simParseActivated(const char *body, bool *out)
{
  const char *p = body != nullptr ? strstr(body, "\"activated\"") : nullptr;
  if (p == nullptr) {
    return false;
  }
  p = strchr(p + strlen("\"activated\""), ':');
  if (p == nullptr) {
    return false;
  }
  ++p;
  while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
    ++p;
  }
  if (strncmp(p, "true", 4) == 0) {
    *out = true;
    return true;
  }
  if (strncmp(p, "false", 5) == 0) {
    *out = false;
    return true;
  }
  return false;
}

bool simStatusTransient(int status)
{
  return status == 0 || status == 408 || status == 429 || status >= 500;
}

void simActBegin(SimAct *act, uint32_t now_ms)
{
  *act          = {};
  act->result   = SimActResult::Running;
  act->pending  = SimActRequest::Get;
  act->start_ms = now_ms;
}

SimActRequest simActDue(SimAct *act, uint32_t now_ms)
{
  if (act->result != SimActResult::Running) {
    return SimActRequest::None;
  }
  if (act->waiting) {
    if (static_cast<int32_t>(now_ms - act->wait_until_ms) < 0) {
      return SimActRequest::None;
    }
    act->waiting = false;
  }
  act->requests++;
  return act->pending;
}

void simActAnswer(SimAct *act, uint32_t now_ms, int status, const char *body)
{
  if (act->result != SimActResult::Running) {
    return;
  }
  char detail[sizeof(act->detail)];
  if (simStatusTransient(status)) {
    if (now_ms - act->start_ms < kSimRetryBudgetMs) {
      act->waiting       = true;
      act->wait_until_ms = now_ms + kSimRetryDelayMs;
      return;
    }
    if (status == 0) {
      finish(act, SimActResult::Unreachable, "no answer");
    } else {
      snprintf(detail, sizeof(detail), "api %d", status);
      finish(act, SimActResult::Unreachable, detail);
    }
    return;
  }

  if (act->pending == SimActRequest::Get) {
    if (status != 200) {
      snprintf(detail, sizeof(detail), "get %d", status);
      finish(act, SimActResult::Error, detail);
      return;
    }
    bool activated = false;
    if (!simParseActivated(body, &activated)) {
      finish(act, SimActResult::Error, "no activated field");
    } else if (activated) {
      finish(act, SimActResult::AlreadyActive, "already active");
    } else {
      act->pending = SimActRequest::Patch;
    }
    return;
  }

  if (status < 200 || status > 299) {
    snprintf(detail, sizeof(detail), "patch %d", status);
    finish(act, SimActResult::Error, detail);
    return;
  }
  finish(act, SimActResult::Activated, "activated");
}

const char *simActResultName(SimActResult result)
{
  switch (result) {
  case SimActResult::Running:       return "running";
  case SimActResult::AlreadyActive: return "already active";
  case SimActResult::Activated:     return "activated";
  case SimActResult::Error:         return "error";
  case SimActResult::Unreachable:   return "unreachable";
  }
  return "?";
}
