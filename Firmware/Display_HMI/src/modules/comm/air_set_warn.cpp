#include "modules/comm/air_set_warn.h"

bool air_set_warn_active(int hwNum, bool airControlOn, double setpointC) {
  return hwNum >= AIR_SET_WARN_MIN_HW && airControlOn &&
         setpointC > AIR_SET_WARN_C + AIR_SET_WARN_EPS_C;
}
