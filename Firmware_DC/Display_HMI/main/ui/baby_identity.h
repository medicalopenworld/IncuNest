/*
 * Who the babies are, as the display knows it (stage D5): the name, the
 * gestational weeks and the age of the active babies, kept in RAM only
 * (decision A8: the name of a baby is never written to the flash of the
 * display, unlike the current one, which keeps it in NVS).
 *
 * The board says who is in charge (CTRL,STATE field activeSeq); this module
 * puts a name to that number for the headings of the main and lock screens
 * and for the exit dialog. It learns from every CTRL,PROFILE_LIST that
 * arrives, whoever asked for it, and from the wizard. After a restart of the
 * display it asks the board for the list by itself; the days of life are
 * then not known until the next wizard (the heading reads "GA n wk").
 *
 * Every function runs in the user-interface task with the LVGL lock held.
 */
#pragma once

#include <cstddef>
#include <cstdint>

#include "ui/ui_root.h"

// Watches the lists that arrive and asks for one when the baby in charge has
// no name here (every refresh of ui_root).
void BabyIdentity_Refresh(const UiFrame &frame);

// The wizard identified a baby (name may be empty: only the age is noted).
void BabyIdentity_Note(uint32_t seq, const char *name, unsigned gest_weeks);
// The board answered the age of a baby in days (CTRL,PROFILE_RANGE).
void BabyIdentity_NoteAge(uint32_t seq, unsigned age_days);
// The baby was discharged.
void BabyIdentity_Forget(uint32_t seq);

// Name and second line ("CGA 31+3 - 10d") of a baby. false when the display
// has no name for it (nothing is then shown: never a guess).
bool BabyIdentity_Get(uint32_t seq, char *name, size_t name_len, char *detail, size_t detail_len);
