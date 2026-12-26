#include "json_reader.h"

#include <stdlib.h>
#include <string.h>

namespace {

bool isSpace(char c)
{
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

const char *skipSpace(const char *p)
{
  while (isSpace(*p)) {
    p++;
  }
  return p;
}

bool isDigit(char c)
{
  return c >= '0' && c <= '9';
}

int hexValue(char c)
{
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

// Four hexadecimal digits at p. The end of the text is not a digit, so this
// never reads past it.
bool hex4(const char *p, uint32_t *out)
{
  uint32_t v = 0;
  for (int i = 0; i < 4; i++) {
    const int d = hexValue(p[i]);
    if (d < 0) {
      return false;
    }
    v = (v << 4) | static_cast<uint32_t>(d);
  }
  *out = v;
  return true;
}

int utf8(uint32_t cp, char out[4])
{
  if (cp < 0x80) {
    out[0] = static_cast<char>(cp);
    return 1;
  }
  if (cp < 0x800) {
    out[0] = static_cast<char>(0xC0 | (cp >> 6));
    out[1] = static_cast<char>(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = static_cast<char>(0xE0 | (cp >> 12));
    out[1] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out[2] = static_cast<char>(0x80 | (cp & 0x3F));
    return 3;
  }
  out[0] = static_cast<char>(0xF0 | (cp >> 18));
  out[1] = static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
  out[2] = static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
  out[3] = static_cast<char>(0x80 | (cp & 0x3F));
  return 4;
}

// One character of the body of a string, at p (never its closing quote): as
// it is, or an escape. Its bytes in UTF-8 go to `out`, `n` of them. Returns
// where the next one starts, or nullptr if the text is not valid there (a
// control character, which covers the end of the text; an escape that does
// not exist; half a surrogate pair).
const char *readChar(const char *p, char out[4], int *n)
{
  if (static_cast<unsigned char>(*p) < 0x20) {
    return nullptr;
  }
  if (*p != '\\') {
    out[0] = *p;
    *n     = 1;
    return p + 1;
  }
  p++;
  char plain = 0;
  switch (*p) {
    case '"':
    case '\\':
    case '/':
      plain = *p;
      break;
    case 'b':
      plain = '\b';
      break;
    case 'f':
      plain = '\f';
      break;
    case 'n':
      plain = '\n';
      break;
    case 'r':
      plain = '\r';
      break;
    case 't':
      plain = '\t';
      break;
    case 'u': {
      uint32_t cp = 0;
      if (!hex4(p + 1, &cp)) {
        return nullptr;
      }
      p += 5;
      if (cp >= 0xD800 && cp <= 0xDBFF) {
        uint32_t low = 0;
        if (p[0] != '\\' || p[1] != 'u' || !hex4(p + 2, &low) || low < 0xDC00 || low > 0xDFFF) {
          return nullptr;
        }
        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
        p += 6;
      } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
        return nullptr;
      }
      *n = utf8(cp, out);
      return p;
    }
    default:
      return nullptr;
  }
  out[0] = plain;
  *n     = 1;
  return p + 1;
}

// p at the opening quote. Returns the character after the closing one.
const char *skipString(const char *p)
{
  p++;
  while (*p != '"') {
    char bytes[4];
    int n = 0;
    p     = readChar(p, bytes, &n);
    if (p == nullptr) {
      return nullptr;
    }
  }
  return p + 1;
}

// -? (0 | [1-9][0-9]*) (. [0-9]+)? ([eE] [+-]? [0-9]+)?
const char *skipNumber(const char *p)
{
  if (*p == '-') {
    p++;
  }
  if (*p == '0') {
    p++;
  } else if (*p >= '1' && *p <= '9') {
    while (isDigit(*p)) {
      p++;
    }
  } else {
    return nullptr;
  }
  if (*p == '.') {
    p++;
    if (!isDigit(*p)) {
      return nullptr;
    }
    while (isDigit(*p)) {
      p++;
    }
  }
  if (*p == 'e' || *p == 'E') {
    p++;
    if (*p == '+' || *p == '-') {
      p++;
    }
    if (!isDigit(*p)) {
      return nullptr;
    }
    while (isDigit(*p)) {
      p++;
    }
  }
  return p;
}

const char *skipWord(const char *p, const char *word)
{
  const size_t n = strlen(word);
  return strncmp(p, word, n) == 0 ? p + n : nullptr;
}

// One value at p, which is not white space. `depth`: how many more arrays or
// objects may open from here. Returns the character after the value, or
// nullptr if there is no valid value at p.
//
// It calls itself for what an array or an object holds. That is a deviation
// from the rule against recursion of MISRA C++:2023, taken with its bound:
// `depth` goes down by one in each call and stops at 0, so there are never
// more than kJsonMaxDepth + 1 calls open, whatever the text says.
const char *skipValue(const char *p, int depth, JsonKind *kind)
{
  switch (*p) {
    case '{': {
      if (depth == 0) {
        return nullptr;
      }
      *kind = JsonKind::Object;
      p     = skipSpace(p + 1);
      if (*p == '}') {
        return p + 1;
      }
      for (;;) {
        if (*p != '"') {
          return nullptr;
        }
        p = skipString(p);
        if (p == nullptr) {
          return nullptr;
        }
        p = skipSpace(p);
        if (*p != ':') {
          return nullptr;
        }
        JsonKind inner = JsonKind::None;
        p              = skipValue(skipSpace(p + 1), depth - 1, &inner);
        if (p == nullptr) {
          return nullptr;
        }
        p = skipSpace(p);
        if (*p == '}') {
          return p + 1;
        }
        if (*p != ',') {
          return nullptr;
        }
        p = skipSpace(p + 1);
      }
    }
    case '[': {
      if (depth == 0) {
        return nullptr;
      }
      *kind = JsonKind::Array;
      p     = skipSpace(p + 1);
      if (*p == ']') {
        return p + 1;
      }
      for (;;) {
        JsonKind inner = JsonKind::None;
        p              = skipValue(p, depth - 1, &inner);
        if (p == nullptr) {
          return nullptr;
        }
        p = skipSpace(p);
        if (*p == ']') {
          return p + 1;
        }
        if (*p != ',') {
          return nullptr;
        }
        p = skipSpace(p + 1);
      }
    }
    case '"':
      *kind = JsonKind::String;
      return skipString(p);
    case 't':
      *kind = JsonKind::Bool;
      return skipWord(p, "true");
    case 'f':
      *kind = JsonKind::Bool;
      return skipWord(p, "false");
    case 'n':
      *kind = JsonKind::Null;
      return skipWord(p, "null");
    default:
      *kind = JsonKind::Number;
      return skipNumber(p);
  }
}

// The value at p, inside a text that jsonParse() already took as valid.
JsonValue valueAt(const char *p)
{
  JsonValue v;
  JsonKind kind   = JsonKind::None;
  const char *end = skipValue(p, kJsonMaxDepth, &kind);
  if (end != nullptr) {
    v.begin = p;
    v.end   = end;
    v.kind  = kind;
  }
  return v;
}

// The string that opens at `quote` reads, without its escapes, as `text`. An
// escaped NUL ends it, as it ends the C string it is compared with.
bool stringIs(const char *quote, const char *text)
{
  const char *p = quote + 1;
  while (*p != '"') {
    char bytes[4];
    int n = 0;
    p     = readChar(p, bytes, &n);
    if (p == nullptr) {
      return false;
    }
    if (n == 1 && bytes[0] == '\0') {
      break;
    }
    if (strncmp(text, bytes, static_cast<size_t>(n)) != 0) {
      return false; // covers the end of `text`: none of these bytes is NUL
    }
    text += n;
  }
  return *text == '\0';
}

} // namespace

bool jsonParse(const char *text, JsonValue *root)
{
  if (root == nullptr) {
    return false;
  }
  *root = JsonValue{};
  if (text == nullptr) {
    return false;
  }
  const char *p   = skipSpace(text);
  JsonKind kind   = JsonKind::None;
  const char *end = skipValue(p, kJsonMaxDepth, &kind);
  if (end == nullptr || *skipSpace(end) != '\0') {
    return false;
  }
  root->begin = p;
  root->end   = end;
  root->kind  = kind;
  return true;
}

JsonValue jsonMember(const JsonValue &object, const char *key)
{
  JsonValue found;
  if (!object.is(JsonKind::Object) || key == nullptr) {
    return found;
  }
  const char *p = skipSpace(object.begin + 1);
  while (*p == '"') {
    const bool match    = stringIs(p, key);
    const char *key_end = skipString(p);
    if (key_end == nullptr) {
      break;
    }
    p = skipSpace(key_end);
    if (*p != ':') {
      break;
    }
    const JsonValue v = valueAt(skipSpace(p + 1));
    if (!v.exists()) {
      break;
    }
    if (match) {
      found = v;
    }
    p = skipSpace(v.end);
    if (*p != ',') {
      break;
    }
    p = skipSpace(p + 1);
  }
  return found;
}

JsonValue jsonFirst(const JsonValue &array)
{
  if (!array.is(JsonKind::Array)) {
    return JsonValue{};
  }
  const char *p = skipSpace(array.begin + 1);
  return *p == ']' ? JsonValue{} : valueAt(p);
}

JsonValue jsonNext(const JsonValue &array, const JsonValue &element)
{
  if (!array.is(JsonKind::Array) || !element.exists() || element.begin <= array.begin ||
      element.end >= array.end) {
    return JsonValue{};
  }
  const char *p = skipSpace(element.end);
  return *p == ',' ? valueAt(skipSpace(p + 1)) : JsonValue{};
}

bool jsonBool(const JsonValue &v, bool *out)
{
  if (!v.is(JsonKind::Bool) || out == nullptr) {
    return false;
  }
  *out = *v.begin == 't';
  return true;
}

bool jsonNumber(const JsonValue &v, double *out)
{
  if (!v.is(JsonKind::Number) || out == nullptr) {
    return false;
  }
  // The text was checked against the grammar of JSON, which is narrower than
  // what strtod() takes: it reads exactly these characters.
  char *end      = nullptr;
  const double d = strtod(v.begin, &end);
  if (end != v.end) {
    return false;
  }
  *out = d;
  return true;
}

bool jsonString(const JsonValue &v, char *out, size_t len)
{
  if (out == nullptr || len == 0) {
    return false;
  }
  out[0] = '\0';
  if (!v.is(JsonKind::String)) {
    return false;
  }
  size_t used   = 0;
  const char *p = v.begin + 1;
  while (*p != '"') {
    char bytes[4];
    int n = 0;
    p     = readChar(p, bytes, &n);
    if (p == nullptr) {
      out[0] = '\0';
      return false;
    }
    if (n == 1 && bytes[0] == '\0') {
      break;
    }
    if (used + static_cast<size_t>(n) >= len) {
      out[0] = '\0';
      return false;
    }
    memcpy(out + used, bytes, static_cast<size_t>(n));
    used += static_cast<size_t>(n);
  }
  out[used] = '\0';
  return true;
}

bool jsonStringEquals(const JsonValue &v, const char *text)
{
  return v.is(JsonKind::String) && text != nullptr && stringIs(v.begin, text);
}
