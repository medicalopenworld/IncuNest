#include "drivers/rtc_pcf8563_codec.h"

#include "protocol.h"

namespace {

// A valid BCD byte has both nibbles in [0, 9]. The nibbles are checked, not
// the result: 0xFF converted blindly gives 165.
bool bcdToDec(uint8_t bcd, unsigned *out)
{
  const unsigned hi = bcd >> 4;
  const unsigned lo = bcd & 0x0F;
  if (hi > 9 || lo > 9) {
    return false;
  }
  *out = hi * 10 + lo;
  return true;
}

unsigned daysInMonth(int year, unsigned month)
{
  static const uint8_t kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
  return (month == 2 && leap) ? 29 : kDays[month - 1];
}

// Days from 1970-01-01 to a date of the proleptic Gregorian calendar.
int64_t daysFromCivil(int year, unsigned month, unsigned day)
{
  year -= month <= 2;
  const int era      = (year >= 0 ? year : year - 399) / 400;
  const unsigned yoe = static_cast<unsigned>(year - era * 400);
  const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
  const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
  return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

} // namespace

bool pcf8563DecodeTime(const uint8_t regs[PCF8563_TIME_REG_COUNT], uint32_t *out_epoch)
{
  if (regs == nullptr || out_epoch == nullptr) {
    return false;
  }
  // VL first: if it is set nothing else matters.
  if ((regs[0] & 0x80) != 0) {
    return false;
  }
  unsigned second = 0, minute = 0, hour = 0, day = 0, month = 0, year2 = 0;
  if (!bcdToDec(regs[0] & 0x7F, &second) || !bcdToDec(regs[1] & 0x7F, &minute) ||
      !bcdToDec(regs[2] & 0x3F, &hour) || !bcdToDec(regs[3] & 0x3F, &day) ||
      !bcdToDec(regs[5] & 0x1F, &month) || !bcdToDec(regs[6], &year2)) {
    return false;
  }
  // The weekday (regs[4]) is redundant with the date and is not read.
  const int year = 2000 + static_cast<int>(year2);
  if (second > 59 || minute > 59 || hour > 23 || month < 1 || month > 12 || day < 1 ||
      day > daysInMonth(year, month)) {
    return false;
  }
  const int64_t epoch =
      daysFromCivil(year, month, day) * 86400 + hour * 3600 + minute * 60 + second;
  if (epoch < static_cast<int64_t>(PROTO_EPOCH_MIN) || epoch >= static_cast<int64_t>(PROTO_EPOCH_MAX)) {
    return false;
  }
  *out_epoch = static_cast<uint32_t>(epoch);
  return true;
}
