#pragma once

// 41c-R2 — reader waveform selection, persisted in NVS.
//
//   namespace "cp_wave", key "page_wave": 18 (default) / 24 / 0
//   namespace "cp_wave", key "refine"   : 0 (default) or 1
//
// page_wave picks the DRAFT frame budget for the reader's page-turn commit:
// 18 = half the stock frame count, 24 = two thirds, 0 = draft OFF (stock Gray3).
// On this panel the page turn is the Gray3 transition, so the driver scales that
// table's frame fields (the FAST bank only serves B/W-only paints). Any value
// other than 24 or 0 falls back to 18.
//
// refine is OFF by default. The refine bank (W37F) is the stock FULL GC family,
// which flashes every pixel through black; at one wash per 300 ms idle stop that
// is worse than the ghosting it removes. Enable it only for a deliberate wash
// test (`CMD:page_refine 1`, persists across reboots).
//
// This affects ONLY reader page turns; menus, settings, lookup and the remote UI
// are byte-identical to baseline.

#include <Arduino.h>
#include <FreeInkDisplay.h>
#include <Preferences.h>
#include <Logging.h>

namespace hal {

inline bool g_pageRefine = false;

inline void loadPageWave() {
  uint8_t v = 18;
  uint8_t r = 0;
  Preferences prefs;
  if (prefs.begin("cp_wave", /*readOnly=*/true)) {
    v = prefs.getUChar("page_wave", 18);
    r = prefs.getUChar("refine", 0);
    prefs.end();
  }
  if (v != 24 && v != 0) v = 18;
  freeink::g_pageWaveDraft = v;
  g_pageRefine = r != 0;
  LOG_INF("EPD", "page_wave=%u (%s) refine=%u", (unsigned)v, v == 0 ? "draft off" : "draft on",
          g_pageRefine ? 1u : 0u);
}

// Persist page_wave and apply it to the next Gray3 commit (no reboot).
inline void setPageWave(uint8_t v) {
  if (v != 24 && v != 0) v = 18;
  freeink::g_pageWaveDraft = v;
  Preferences prefs;
  if (prefs.begin("cp_wave", /*readOnly=*/false)) {
    prefs.putUChar("page_wave", v);
    prefs.end();
  }
  LOG_INF("EPD", "page_wave=%u (persisted)", (unsigned)v);
}

inline bool pageRefineEnabled() { return g_pageRefine; }

// Persist the switch and apply it live. ReaderActivity re-reads this every loop,
// so the next idle refine follows immediately without a reboot.
inline void setPageRefine(bool on) {
  g_pageRefine = on;
  Preferences prefs;
  if (prefs.begin("cp_wave", /*readOnly=*/false)) {
    prefs.putUChar("refine", on ? 1 : 0);
    prefs.end();
  }
  LOG_INF("EPD", "page_refine=%u (persisted)", on ? 1u : 0u);
}

}  // namespace hal
