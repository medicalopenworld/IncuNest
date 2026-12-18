#pragma once
/*
 * The family notice ("hold my hand"), safe between tasks, as family_state of
 * the current firmware: the ThingsBoard client applies the attributes, the
 * communication task takes CTRL,FAMILY for the display, and a discharge ends
 * the notice.
 */
#include <stdint.h>

#include "tb_family.h"

// from_request: the answer to our request on connecting, not a live change.
void familyApply(const TbFamilyAttrs &attrs, bool from_request);
void familyOnDischarge();
// True if *out must go to the display (it changed, it expired, or force).
bool familyTakeMsg(uint32_t now_ms, bool force, FamilyMsg *out);
