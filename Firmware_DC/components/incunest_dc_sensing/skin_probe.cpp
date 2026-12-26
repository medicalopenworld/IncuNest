#include "skin_probe.h"

#include <cmath>
#include <cstddef>

namespace {

struct YsiPoint {
  float tempC;
  float resistance;
};

// Copied as it is from the current firmware, whose note says: theoretical
// Steinhart-Hart base of the YSI 44006 (2252 ohm at 25 degC, A=1.4733e-3,
// B=2.3730e-4, C=1.0540e-7) with a correction of +0.37 degC taken from one
// real calibration point (36 degC read 36.6 degC):
// R_corr(T) = R_theory(T - 0.37 degC) for each entry.
// The current firmware stops at 10 degC and 42 degC. The entries from 4 degC
// to 9 degC and from 43 degC to 51 degC come from the same formula, so that
// the table reaches the open (6000 ohm) and short (800 ohm) thresholds of
// skin_chain.cpp: between them a probe always gives a temperature, and a hot
// probe keeps the skin thermal cut-out instead of reading as no reading.
// Resistances in descending order (NTC: hotter means less resistance).
constexpr YsiPoint ysi400Table[] = {
    {4.0f, 6137.0f},  {5.0f, 5839.0f},  {6.0f, 5557.0f},  {7.0f, 5290.0f},
    {8.0f, 5038.0f},  {9.0f, 4799.0f},
    {10.0f, 4574.0f}, {11.0f, 4361.0f}, {12.0f, 4156.0f}, {13.0f, 3964.0f},
    {14.0f, 3781.0f}, {15.0f, 3607.0f}, {16.0f, 3443.0f}, {17.0f, 3288.0f},
    {18.0f, 3141.0f}, {19.0f, 3000.0f}, {20.0f, 2867.0f}, {21.0f, 2741.0f},
    {22.0f, 2621.0f}, {23.0f, 2506.0f}, {24.0f, 2397.0f}, {25.0f, 2293.0f},
    {26.0f, 2194.0f}, {27.0f, 2100.0f}, {28.0f, 2011.0f}, {29.0f, 1927.0f},
    {30.0f, 1846.0f}, {31.0f, 1768.0f}, {32.0f, 1695.0f}, {33.0f, 1626.0f},
    {34.0f, 1559.0f}, {35.0f, 1495.0f}, {36.0f, 1435.0f}, {37.0f, 1377.0f},
    {38.0f, 1322.0f}, {39.0f, 1270.0f}, {40.0f, 1221.0f}, {41.0f, 1173.0f},
    {42.0f, 1127.0f},
    {43.0f, 1080.0f}, {44.0f, 1038.0f}, {45.0f, 998.0f},  {46.0f, 960.0f},
    {47.0f, 923.0f},  {48.0f, 888.0f},  {49.0f, 855.0f},  {50.0f, 823.0f},
    {51.0f, 792.0f},
};

float resistanceToTempYSI400(float rntc)
{
  const size_t n = sizeof(ysi400Table) / sizeof(ysi400Table[0]);
  if (rntc <= 0.0f) {
    return NAN;
  }
  for (size_t i = 0; i + 1 < n; i++) {
    const float r1 = ysi400Table[i].resistance;
    const float r2 = ysi400Table[i + 1].resistance;
    if (rntc <= r1 && rntc >= r2) {
      const float t1   = ysi400Table[i].tempC;
      const float t2   = ysi400Table[i + 1].tempC;
      const float frac = (rntc - r1) / (r2 - r1);
      return t1 + frac * (t2 - t1);
    }
  }
  return NAN;
}

} // namespace

float adcToResistance(float adcReading_mV)
{
  constexpr float rTop = 2260.0f; // divider resistor, ohms, 0.1 %
  constexpr float vExc = 2.500f;  // V19: U3 = LM4040AIM3X-2.5, fed from IO18 through R83
  if (adcReading_mV <= 0.0f || adcReading_mV >= vExc * 1000.0f) {
    return NAN;
  }
  const float vm = adcReading_mV / 1000.0f;
  return rTop * vm / (vExc - vm);
}

float adcToCelsius(float adcReading_mV)
{
  const float rntc = adcToResistance(adcReading_mV);
  if (std::isnan(rntc)) {
    return NAN;
  }
  return resistanceToTempYSI400(rntc);
}
