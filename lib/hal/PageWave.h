#pragma once

// 41c-R2 / 41d-M — reader waveform selection, persisted in NVS.
//
//   namespace "cp_wave", key "page_wave": 18 / 24 / 0
//   namespace "cp_wave", key "refine"   : 0 / 1
//
// 41d-M SAFETY STATE: both switches are LOCKED OFF.
//
// Device verdict on the whole 41c family (2026-12-08):
//   * G3-18 (half frames): the first page carried the previous page's text
//     through (ghosting), busy 311 ms — not shippable at any speed.
//   * G3-24 (two thirds): no perceived speed-up.
//   * W37F refine: half-white flash, black flash, and a double fire (two W37F
//     commits before one `refine done`).
// The reader page turn is back to the stock G3-37 Gray3 table only.
//
// The NVS keys and the [WAVE] logging facility stay (41d-M reuses them for
// measurement), but loadPageWave() and both setters force 0/false and log the
// stored value so a future waveform can re-use the namespace without a migration.
// Only the reader is affected; menus/settings/remote stay byte-identical.

#include <Arduino.h>
#include <FreeInkDisplay.h>
#include <Preferences.h>
#include <Logging.h>

namespace hal {

inline bool g_pageRefine = false;

// 41d-M: the LUT frame-cut family is closed until a new table is proven on
// device. Flip only with a fresh design (and a new device verdict).
inline constexpr bool kDraftLockedOff = true;

inline void loadPageWave() {
  uint8_t storedWave = 0;
  uint8_t storedRefine = 0;
  Preferences prefs;
  if (prefs.begin("cp_wave", /*readOnly=*/true)) {
    storedWave = prefs.getUChar("page_wave", 0);
    storedRefine = prefs.getUChar("refine", 0);
    prefs.end();
  }
  const uint8_t v = kDraftLockedOff ? 0 : storedWave;
  const bool r = kDraftLockedOff ? false : (storedRefine != 0);
  freeink::g_pageWaveDraft = v;
  g_pageRefine = r;
  LOG_INF("EPD", "page_wave=%u->%u refine=%u->%u (41d-M locked off, stock G3-37)", (unsigned)storedWave,
          (unsigned)v, (unsigned)storedRefine, r ? 1u : 0u);
}

// Persist page_wave (field notes only) and keep the runtime at stock.
inline void setPageWave(uint8_t v) {
  Preferences prefs;
  if (prefs.begin("cp_wave", /*readOnly=*/false)) {
    prefs.putUChar("page_wave", v);
    prefs.end();
  }
  freeink::g_pageWaveDraft = kDraftLockedOff ? 0 : (v == 24 || v == 18 ? v : 0);
  LOG_INF("EPD", "page_wave=%u requested, runtime=%u (41d-M)", (unsigned)v,
          (unsigned)freeink::g_pageWaveDraft);
}

inline bool pageRefineEnabled() { return g_pageRefine; }

// Persist the switch (field notes only) and keep the refine path disarmed.
inline void setPageRefine(bool on) {
  Preferences prefs;
  if (prefs.begin("cp_wave", /*readOnly=*/false)) {
    prefs.putUChar("refine", on ? 1 : 0);
    prefs.end();
  }
  g_pageRefine = kDraftLockedOff ? false : on;
  LOG_INF("EPD", "page_refine=%u requested, runtime=%u (41d-M)", on ? 1u : 0u, g_pageRefine ? 1u : 0u);
}

}  // namespace hal
