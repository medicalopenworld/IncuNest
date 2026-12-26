/*
 * Baby profiles on the motherBoard: step C2 of E1.2.
 *
 * The store (baby_store.h) on NVS and LittleFS, and the session
 * (baby_session.h): the messages of the baby assistant of the display, the
 * baby in charge and the minutes of therapy of each baby.
 *
 * Everything here belongs to the communication task, which is the only one
 * that touches the store, as in the current firmware. The exceptions say so:
 * the status and the request of a wipe may come from any task.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "baby_session.h"

// Mounts the filesystem and loads what is stored. Call once, from the
// communication task, before anything else here. therapyResumed: a control or
// the phototherapy goes on after a reset.
void babyModuleInit(BabySession::SendFn send, bool therapyResumed);

// One line of the display of kind HmiLine::Profile.
BabyLineResult babyModuleHandleLine(const char *line);

// With every valid command of the display: is any therapy ordered on?
void babyModuleOnCommand(bool anyTherapyOrdered);

// About once a second. photoExposure: the lamp is really lit for the baby.
// Also carries out a wipe asked for by the bench, logs what the store
// counted as wrong and refreshes the status.
void babyModuleTick(bool photoExposure, bool thermoOn, bool humidityOn, uint32_t nowMs);

// The baby in charge, 0 if nobody is (field 24 of CTRL,STATE).
uint32_t babyModuleActiveSeq(void);
// The temperature control has been off for 15 minutes for a registered baby
// that has not gone out (BabySession::controlOffDue()), as of the last tick.
bool babyModuleControlOffDue(void);

// --- From any task -------------------------------------------------------------

// Bench only: asks the communication task to wipe every baby (slots,
// counters, history and weight curves). The code must be 1234, as the
// /config,BABY_WIPE of the current firmware. false if the code is wrong.
bool babyModuleRequestWipe(int code);

// The "baby" object of /debug/state, without its name. No personal data: seqs
// and counts only. Returns the length, 0 if it does not fit.
size_t babyModuleJson(char *buf, size_t len);
