#include "modules/factory_test/sim_active_store.h"

#include <Preferences.h>
#include <string.h>

#include "config/preferences_keys.h"
#include "modules/factory_test/factory_test_api.h" // ONOMONDO_ICCID_PREFIX
#include "modules/factory_test/sim_act_policy.h"

void sim_active_remember(const char *iccid) {
  if (iccid == nullptr || strncmp(iccid, ONOMONDO_ICCID_PREFIX,
                                  strlen(ONOMONDO_ICCID_PREFIX)) != 0) {
    return;
  }
  if (sim_active_is(iccid)) return;
  Preferences p;
  p.begin(NS_FTEST, false);
  p.putString(KEY_FTEST_SIM_OK, iccid);
  p.end();
}

void sim_active_forget(void) {
  Preferences p;
  p.begin(NS_FTEST, false);
  if (p.isKey(KEY_FTEST_SIM_OK)) p.remove(KEY_FTEST_SIM_OK);
  p.end();
}

bool sim_active_is(const char *iccid) {
  char stored[24] = "";
  Preferences p;
  // En solo lectura begin() falla si el namespace aun no existe: nada guardado.
  if (!p.begin(NS_FTEST, true)) return false;
  if (p.isKey(KEY_FTEST_SIM_OK)) {
    p.getString(KEY_FTEST_SIM_OK, stored, sizeof(stored));
  }
  p.end();
  return sim_iccid_matches(stored, iccid);
}
