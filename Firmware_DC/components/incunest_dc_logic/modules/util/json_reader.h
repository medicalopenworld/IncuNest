#pragma once
/*
 * A small reader of JSON text, for the few messages the unit has to read
 * (the family notice of ThingsBoard, the remote configuration). It took the
 * place of the ArduinoJson library, which was a whole third-party item for
 * three uses.
 *
 * How it works: jsonParse() checks that the WHOLE text is one JSON value as
 * RFC 8259 defines it, and from then on every value is a view into that text
 * (two pointers and a kind). No heap, no copy and no document pool, so there
 * is no size above which a message is silently refused: the only limits are
 * the depth of nesting and the buffer the caller gives to jsonString().
 *
 * Stricter than the library it replaces, on purpose. That one also took keys
 * without quotes, strings in single quotes, numbers such as "+1" or ".5",
 * control characters inside a string and anything at all after the first
 * value. None of that is JSON and none of it is refused in silence here: the
 * text is not valid, jsonParse() returns false and the caller ignores the
 * message as a whole.
 *
 * Stricter than RFC 8259 itself in one point: half a surrogate pair written
 * as an escape (a "u" escape of d83d with no low half after it) is in the grammar of the
 * RFC, but it is no character, so the text is refused here. The library took
 * it.
 *
 * A view is valid while the text it points into is.
 */
#include <stddef.h>
#include <stdint.h>

enum class JsonKind : uint8_t { None, Null, Bool, Number, String, Array, Object };

struct JsonValue {
  const char *begin = nullptr; // first character of the value
  const char *end   = nullptr; // one past its last character
  JsonKind kind     = JsonKind::None;

  bool exists() const { return kind != JsonKind::None; }
  bool is(JsonKind k) const { return kind == k; }
};

// Arrays and objects inside one another: as many levels as the library this
// replaces took by default. One more and the text is refused.
inline constexpr int kJsonMaxDepth = 10;

// The whole text is one JSON value, with nothing but white space around it.
// false (and *root left as "None") if it is not.
bool jsonParse(const char *text, JsonValue *root);

// The member of an object with that key; "None" if `object` is not an object
// or has no such member. With a repeated key, the last one, a null too (the
// library this replaces kept the one before a null). The key of the text may
// come with escapes.
JsonValue jsonMember(const JsonValue &object, const char *key);

// Walk over the elements of an array: jsonFirst(), then jsonNext() with the
// element in hand, until "None". "None" at once if `array` is not an array.
JsonValue jsonFirst(const JsonValue &array);
JsonValue jsonNext(const JsonValue &array, const JsonValue &element);

// true or false. false returned if the value is not a boolean; *out untouched.
bool jsonBool(const JsonValue &v, bool *out);

// A number, integer or not. A number too large for a double comes as an
// infinity, as strtod() gives it. false if the value is not a number.
bool jsonNumber(const JsonValue &v, double *out);

// The text of a string without its escapes, as a C string. false if the value
// is not a string or its text does not fit in `len` with its end; `out` then
// holds an empty string. An escaped NUL (\u0000) ends the C string there.
bool jsonString(const JsonValue &v, char *out, size_t len);

// The value is a string and its text, without escapes, is exactly `text`.
bool jsonStringEquals(const JsonValue &v, const char *text);
