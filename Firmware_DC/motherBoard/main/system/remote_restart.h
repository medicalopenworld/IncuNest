#pragma once
/*
 * Remote restart from ThingsBoard (RPC "restart"), as the current firmware
 * (system/remote_restart.cpp there): refused while a therapy is on, then the
 * display first (CTRL,RESTART, and its rail cut if it does not answer), then
 * the board. The rules are remote_restart_policy.h, shared with the current
 * firmware.
 */
#include "modules/control/remote_restart_policy.h"

// Checks the state now and, if allowed, starts the sequence in a task of its
// own (it waits a few seconds so that the RPC answer goes out first).
RemoteRestartVerdict remoteRestartRequest(const char *transport);
