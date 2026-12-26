#pragma once
/*
 * The text of a number inside the JSON the unit sends, written exactly as the
 * ArduinoJson library (6.21.5) wrote it, so that taking that library out
 * changed not one character of what reaches ThingsBoard.
 *
 * The rules of that text, kept here: up to nine digits after the point,
 * rounded, with the zeros at the end removed; an exponent ("e-05" is written
 * "e-5") from 1e7 up and from 1e-5 down; "null" for a value that is not a
 * number or not finite. It is not the shortest text that reads back as the
 * same value, and it is not meant to be: it is the one the server has always
 * received.
 *
 * The arithmetic is the one of that library (MIT licence, Benoit Blanchon),
 * written again here; a host test holds its results for a set of values taken
 * from the library itself before it was removed.
 */
#include <stddef.h>
#include <stdint.h>

// Text of `value`, with its end. Returns its length, or 0 if it does not fit
// in `len` (the longest text takes 17 characters and the end).
size_t jsonDoubleText(double value, char *out, size_t len);

// Text of an unsigned integer, with its end. Returns its length, or 0 if it
// does not fit in `len` (at most 20 characters and the end).
size_t jsonUnsignedText(uint64_t value, char *out, size_t len);
