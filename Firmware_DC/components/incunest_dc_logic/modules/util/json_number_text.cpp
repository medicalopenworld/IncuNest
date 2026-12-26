#include "json_number_text.h"

#include <math.h>
#include <string.h>

namespace {

// 1e1, 1e2, 1e4 ... 1e256 and their inverses, by their bits: the very values
// the library used, whatever the compiler makes of a decimal literal.
constexpr uint64_t kPositivePowers[9] = {
    0x4024000000000000ull, 0x4059000000000000ull, 0x40C3880000000000ull,
    0x4197D78400000000ull, 0x4341C37937E08000ull, 0x4693B8B5B5056E17ull,
    0x4D384F03E93FF9F5ull, 0x5A827748F9301D32ull, 0x75154FDD7F73BF3Cull,
};
constexpr uint64_t kNegativePowers[9] = {
    0x3FB999999999999Aull, 0x3F847AE147AE147Bull, 0x3F1A36E2EB1C432Dull,
    0x3E45798EE2308C3Aull, 0x3C9CD2B297D889BCull, 0x3949F623D5A8A733ull,
    0x32A50FFD44F4A73Dull, 0x255BBA08CF8C979Dull, 0x0AC8062864AC6F43ull,
};

constexpr double kExponentFrom = 1e7;  // from here up, with an exponent
constexpr double kExponentBelow = 1e-5; // from here down, with an exponent

double fromBits(uint64_t bits)
{
  double d;
  memcpy(&d, &bits, sizeof(d));
  return d;
}

// Brings `value` (positive) between 1 and 10 when it is outside the range
// written without exponent, and returns the power of ten taken out.
int normalize(double *value)
{
  int powers = 0;
  int index  = 8;
  int bit    = 1 << index;

  if (*value >= kExponentFrom) {
    for (; index >= 0; index--) {
      if (*value >= fromBits(kPositivePowers[index])) {
        *value *= fromBits(kNegativePowers[index]);
        powers += bit;
      }
      bit >>= 1;
    }
  }
  if (*value > 0 && *value <= kExponentBelow) {
    for (; index >= 0; index--) {
      if (*value < fromBits(kNegativePowers[index]) * 10) {
        *value *= fromBits(kPositivePowers[index]);
        powers -= bit;
      }
      bit >>= 1;
    }
  }
  return powers;
}

struct Text {
  char *out;
  size_t len;
  size_t used = 0;
  bool full   = false;

  void put(char c)
  {
    if (used + 1 >= len) {
      full = true;
      return;
    }
    out[used++] = c;
  }

  void unsignedNumber(uint64_t v)
  {
    char digits[20];
    int n = 0;
    do {
      digits[n++] = static_cast<char>('0' + v % 10);
      v /= 10;
    } while (v != 0);
    while (n > 0) {
      put(digits[--n]);
    }
  }

  size_t finish()
  {
    if (full || len == 0) {
      if (len != 0) {
        out[0] = '\0';
      }
      return 0;
    }
    out[used] = '\0';
    return used;
  }
};

} // namespace

size_t jsonDoubleText(double value, char *out, size_t len)
{
  if (out == nullptr) {
    return 0;
  }
  Text t{out, len};
  if (isnan(value) || isinf(value)) {
    for (const char *p = "null"; *p != '\0'; p++) {
      t.put(*p);
    }
    return t.finish();
  }
  if (value < 0.0) {
    t.put('-');
    value = -value;
  }

  uint32_t max_decimal = 1000000000u;
  int decimal_places   = 9;
  int exponent         = normalize(&value);

  uint32_t integral = static_cast<uint32_t>(value);
  // One decimal place less for every digit of the integral part after the first.
  for (uint32_t tmp = integral; tmp >= 10; tmp /= 10) {
    max_decimal /= 10;
    decimal_places--;
  }

  double remainder = (value - static_cast<double>(integral)) * static_cast<double>(max_decimal);
  uint32_t decimal = static_cast<uint32_t>(remainder);
  remainder        = remainder - static_cast<double>(decimal);

  // Rounding: one more if what is left is a half or more.
  decimal += static_cast<uint32_t>(remainder * 2);
  if (decimal >= max_decimal) {
    decimal = 0;
    integral++;
    if (exponent != 0 && integral >= 10) {
      exponent++;
      integral = 1;
    }
  }

  while (decimal % 10 == 0 && decimal_places > 0) {
    decimal /= 10;
    decimal_places--;
  }

  t.unsignedNumber(integral);
  if (decimal_places > 0) {
    char digits[9];
    for (int i = decimal_places - 1; i >= 0; i--) {
      digits[i] = static_cast<char>('0' + decimal % 10);
      decimal /= 10;
    }
    t.put('.');
    for (int i = 0; i < decimal_places; i++) {
      t.put(digits[i]);
    }
  }
  if (exponent != 0) {
    t.put('e');
    if (exponent < 0) {
      t.put('-');
      exponent = -exponent;
    }
    t.unsignedNumber(static_cast<uint64_t>(exponent));
  }
  return t.finish();
}

size_t jsonUnsignedText(uint64_t value, char *out, size_t len)
{
  if (out == nullptr) {
    return 0;
  }
  Text t{out, len};
  t.unsignedNumber(value);
  return t.finish();
}
