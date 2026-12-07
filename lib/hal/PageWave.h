#pragma once

// 41c-R1 — reader draft waveform selection, persisted in NVS.
//
//   namespace "cp_wave", key "page_wave": 18 (default) or 24.
//
// Read once at boot into freeink::g_pageWave, which the A4 driver consults on
// every draft fast-load. Write the key with `esptool.py ... nvs` or any NVS
// tool and reboot to A/B the two draft banks without reflashing. Any value
// other than 24 falls back to 18. This affects ONLY reader page-turn drafts;
// menus, settings, lookup and the remote UI are byte-identical to baseline.

#include <Arduino.h>
#include <FreeInkDisplay.h>
#include <Preferences.h>
#include <Logging.h>

namespace hal {

inline void loadPageWave() {
  uint8_t v = 18;
  Preferences prefs;
  if (prefs.begin("cp_wave", /*readOnly=*/true)) {
    v = prefs.getUChar("page_wave", 18);
    prefs.end();
  }
  if (v != 24) v = 18;
  freeink::g_pageWaveDraft = v;
  LOG_INF("EPD", "page_wave=%u (W%u draft)", (unsigned)v, (unsigned)v);
}

}  // namespace hal
