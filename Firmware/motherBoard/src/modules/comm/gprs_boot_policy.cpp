#include "modules/comm/gprs_boot_policy.h"

// Ver gprs_boot_policy.h para la historia y el porque.

bool gprs_boot_policy_disable_gprs(int reset_reason) {
  switch (reset_reason) {
  case GPRS_BOOT_RST_PANIC:
  case GPRS_BOOT_RST_INT_WDT:
  case GPRS_BOOT_RST_TASK_WDT:
  case GPRS_BOOT_RST_WDT:
    return true;
  default:
    // GPRS_BOOT_RST_SW incluido: es un reinicio deliberado, no una caida.
    return false;
  }
}
