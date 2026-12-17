/*
 * State of the display for the bench network (/debug/state): link with the
 * board, what it last sent, the panel and the touch screen.
 */
#pragma once

#include <cstddef>

// Writes ,"hmi":{...} into buf. Returns the characters written, 0 if it does
// not fit.
size_t hmiStateJson(char *buf, size_t len);
