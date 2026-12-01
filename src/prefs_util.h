#pragma once
// Preferences::begin(ns, true) logs "nvs_open failed: NOT_FOUND" for a namespace nothing has
// been saved in yet (no MFA set up, no alarms, ...): at every boot, and harmless. This opens
// it read-only only when it has entries; false (nothing to load) otherwise.
#include <Preferences.h>
#include <nvs.h>

inline bool openSaved(Preferences &p, const char *ns) {
  nvs_iterator_t it = nvs_entry_find("nvs", ns, NVS_TYPE_ANY);
  if (!it) return false;
  nvs_release_iterator(it);
  return p.begin(ns, true);
}
