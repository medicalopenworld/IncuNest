/*
 * What the motherBoard adds to GET /debug/state of the bench network.
 * Development aid: it reads the sensors on demand, from the HTTP task.
 */
#pragma once

#include <cstddef>

// Writes ,"board":{...} into buf and returns the number of characters.
size_t boardStateJson(char *buf, size_t len);
