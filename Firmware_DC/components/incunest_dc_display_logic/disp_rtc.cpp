#include "disp_rtc.h"

#include "civil_time.h"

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

uint8_t decToBcd(unsigned v)
{
  return static_cast<uint8_t>(((v / 10) << 4) | (v % 10));
}

// Offset to unsigned so that the quarters fit in a byte.
constexpr int kTzBias = 48;
// "Something is written here": without it UTC-12 with unknown sources would
// pack as 0 and look like an empty NVS.
constexpr uint32_t kMagic = 1u << 16;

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

bool pcf8563EncodeTime(uint32_t epoch, uint8_t regs[PCF8563_TIME_REG_COUNT])
{
  if (regs == nullptr || epoch < PROTO_EPOCH_MIN || epoch >= PROTO_EPOCH_MAX) {
    return false;
  }
  int year       = 0;
  unsigned month = 0, day = 0, hour = 0, minute = 0, second = 0, weekday = 0;
  civil_from_unix_utc(epoch, &year, &month, &day, &hour, &minute, &second, &weekday);
  regs[0] = decToBcd(second); // VL 0
  regs[1] = decToBcd(minute);
  regs[2] = decToBcd(hour);
  regs[3] = decToBcd(day);
  regs[4] = static_cast<uint8_t>(weekday & 0x07); // 0 = Sunday, as the chip
  regs[5] = decToBcd(month);                      // century bit 0
  regs[6] = decToBcd(static_cast<unsigned>(year - 2000));
  return true;
}

uint32_t rtcStorePack(const RtcStoredTz *tz)
{
  if (tz == nullptr) {
    return kRtcStoreEmpty;
  }
  const uint32_t q = static_cast<uint32_t>(static_cast<int>(tz->tzQuarters) + kTzBias) & 0xFFu;
  const uint32_t s = (static_cast<uint32_t>(tz->tzSource) & 0x0Fu) << 8;
  const uint32_t r = (static_cast<uint32_t>(tz->src) & 0x0Fu) << 12;
  return kMagic | r | s | q;
}

bool rtcStoreUnpack(uint32_t word, RtcStoredTz *out)
{
  if (out == nullptr) {
    return false;
  }
  out->tzQuarters = 0;
  out->tzSource   = TZ_SOURCE_NONE;
  out->src        = PROTO_TIME_SOURCE_NONE;
  if ((word & kMagic) == 0) {
    return false;
  }
  const int quarters    = static_cast<int>(word & 0xFFu) - kTzBias;
  const unsigned source = (word >> 8) & 0x0Fu;
  const unsigned rank   = (word >> 12) & 0x0Fu;
  if (quarters < PROTO_TZ_QUARTERS_MIN || quarters > PROTO_TZ_QUARTERS_MAX ||
      source > TZ_SOURCE_MANUAL || rank > PROTO_TIME_SOURCE_MANUAL) {
    return false;
  }
  out->tzQuarters = static_cast<int8_t>(quarters);
  out->tzSource   = static_cast<uint8_t>(source);
  out->src        = static_cast<Proto_TimeSource>(rank);
  return true;
}

bool rtcShouldWrite(uint32_t incoming_epoch, Proto_TimeSource incoming_src, uint32_t rtc_epoch,
                    Proto_TimeSource stored_src)
{
  // Epoch 0 is "the board has no time yet", the normal case of a start
  // without network; the window also covers any absurd value.
  if (incoming_epoch < PROTO_EPOCH_MIN || incoming_epoch >= PROTO_EPOCH_MAX) {
    return false;
  }
  // An unknown source improves nothing, not even an empty chip.
  if (incoming_src == PROTO_TIME_SOURCE_NONE) {
    return false;
  }
  if (stored_src == PROTO_TIME_SOURCE_MANUAL && incoming_src == PROTO_TIME_SOURCE_NTP) {
    stored_src = PROTO_TIME_SOURCE_NTP;
  }
  if (incoming_src > stored_src) {
    return true;
  }
  if (incoming_src < stored_src) {
    return false;
  }
  // Same rank: only if the chip has drifted, or holds nothing.
  if (rtc_epoch == 0) {
    return true;
  }
  const uint32_t diff =
      incoming_epoch > rtc_epoch ? incoming_epoch - rtc_epoch : rtc_epoch - incoming_epoch;
  return diff > kRtcWriteDriftToleranceS;
}
