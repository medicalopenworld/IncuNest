/*
 * State of the display for the bench network (/debug/state): the link with
 * the board and what it last sent, the panel and the touch screen, and the
 * figures each stage compares with the one before (risk table of the plan):
 * largest free block of internal RAM, lines of the bounce buffers, stack
 * high-water marks of the link and user-interface tasks.
 *
 * Never personal data: no alarm texts, no baby, no line of the board.
 */
#pragma once

#include <cstddef>

// Writes ,"hmi":{...} into buf. Returns the characters written, 0 if it does
// not fit.
size_t hmiStateJson(char *buf, size_t len);
