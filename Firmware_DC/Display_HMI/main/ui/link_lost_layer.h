/*
 * The display's own link-lost warning (stage D1).
 *
 * With the link lost the board may be dead and silent, so this is the one
 * alarm condition the display must announce by itself. When the link task
 * declares it (DispLinkSnapshot::lost) a band on lv_layer_top() says so,
 * flashing as a MEDIUM priority alarm (IEC 60601-1-8 6.3.2.2.1 Table 2, the
 * priority the board gives ALARM_HMI_LINK_LOST), with a button that pauses
 * the display's buzzer for 10 minutes (6.8: audio paused, not off) and the
 * time of pause left. The current display has the pause button but nothing
 * reaches it (plan, section 6); here it is always at hand.
 *
 * While the link is lost the figures of the main screen show "--"
 * (screen_main, UiFrame::tel_live).
 */
#pragma once

#include "ui/ui_root.h"

void LinkLostLayer_Create(void);

void LinkLostLayer_Refresh(const UiFrame &frame);

// true while the band is shown (the alarm band then goes below it).
bool LinkLostLayer_Shown(void);
