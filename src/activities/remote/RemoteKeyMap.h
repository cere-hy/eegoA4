#pragma once

// ---------------------------------------------------------------------------
// R7 §1 + R7-U3 — physical volume keys carry Pico tilt semantics.
//
//   side volume keys:              mouse mode (param 1|step<<2) [as R7]
//   video mode (param 0) [SWAPPED]   vol+  -> ev10 TILT_L
//   vol+  -> ev11 TILT_R             vol-  -> ev11 TILT_R
//   vol-  -> ev10 TILT_L
//
// 30739 field check: mouse mode direction was correct and is left byte-for-byte
// unchanged; video mode was reported inverted (down key scrolled forward, up
// key scrolled backward), so R7-U3 swaps ONLY the two video-mode event ids.
// Under-screen Left/Right keep volumeEvent() (ev10/ev11) untouched — they are
// a separate physical path and were not part of the field report.
// Direction anchoring: ev10 == left tilt, ev11 == right tilt, matching Pico's
// negative/positive angle convention. Never ev5/ev6 — the on-screen volume
// keys (grid cells 3 and 5) keep those; they are a separate signal.
//
// Kept header-only and constexpr so the host suite can assert the mapping
// without dragging in MappedInputManager or the display stack.
// ---------------------------------------------------------------------------

#include <remote_evt.h>

namespace remotekey {

// Under-screen Left/Right path (and the R7 baseline): plus -> ev10, minus -> ev11.
// Kept unchanged by R7-U3 — the field report concerned side volume keys only.
constexpr uint8_t volumeEvent(bool plus) { return plus ? REMOTE_EVT_TILT_L : REMOTE_EVT_TILT_R; }

// R7-U3 — side physical volume keys, by mode.
//   mouseMode=true  : plus -> ev10, minus -> ev11  (identical to R7 / volumeEvent)
//   mouseMode=false : plus -> ev11, minus -> ev10  (video mode pair swapped)
// Only the event id changes; param (0 in video, 1|(step<<2) in mouse) is untouched.
constexpr uint8_t sideVolumeEvent(bool plus, bool mouseMode) {
  const bool emitL = mouseMode ? plus : !plus;
  return emitL ? REMOTE_EVT_TILT_L : REMOTE_EVT_TILT_R;
}

// Video mode: 0. Mouse mode: 1 | (step << 2) => big 1 / mid 5 / small 9.
constexpr uint32_t volumeParam(bool mouseMode, uint8_t step) {
  return mouseMode ? rm_mode_param(step) : 0u;
}

// R7 §4 regression guard: the physical path must never fall back to ev5/ev6
// (and never to the old 4-state 7/11 scheme).
static_assert(volumeEvent(true) == 10, "R7: vol+ must be ev10 TILT_L");
static_assert(volumeEvent(false) == 11, "R7: vol- must be ev11 TILT_R");
static_assert(volumeEvent(true) != REMOTE_EVT_VOL_UP, "R7: vol+ must not emit ev5");
static_assert(volumeEvent(false) != REMOTE_EVT_VOL_DOWN, "R7: vol- must not emit ev6");
static_assert(volumeEvent(true) != volumeEvent(false), "R7: two directions, two events");
static_assert(volumeParam(false, 0) == 0 && volumeParam(false, 2) == 0, "R7: video param 0");
static_assert(volumeParam(true, 0) == 1 && volumeParam(true, 1) == 5 && volumeParam(true, 2) == 9,
              "R7: mouse param 1/5/9");
static_assert((volumeParam(true, 1) & RM_PARAM_MODE_MASK) == 1,
              "R7: receiver must test mode via param & 0x3, not param == 1");

// R7-U3 regression guards: mouse mode byte-identical, video mode swapped.
static_assert(sideVolumeEvent(true, true) == 10, "R7-U3: mouse vol+ stays ev10 TILT_L");
static_assert(sideVolumeEvent(false, true) == 11, "R7-U3: mouse vol- stays ev11 TILT_R");
static_assert(sideVolumeEvent(true, false) == 11, "R7-U3: video vol+ -> ev11 TILT_R");
static_assert(sideVolumeEvent(false, false) == 10, "R7-U3: video vol- -> ev10 TILT_L");
static_assert(sideVolumeEvent(true, true) == volumeEvent(true) &&
                  sideVolumeEvent(false, true) == volumeEvent(false),
              "R7-U3: mouse side keys identical to baseline volumeEvent");
static_assert(sideVolumeEvent(true, false) != sideVolumeEvent(false, false),
              "R7-U3: two video directions, two events");
static_assert(sideVolumeEvent(true, false) != REMOTE_EVT_VOL_UP &&
                  sideVolumeEvent(false, false) != REMOTE_EVT_VOL_DOWN &&
                  sideVolumeEvent(true, true) != REMOTE_EVT_VOL_UP &&
                  sideVolumeEvent(false, true) != REMOTE_EVT_VOL_DOWN,
              "R7-U3: side keys never fall back to ev5/ev6");
static_assert(volumeEvent(true) == 10 && volumeEvent(false) == 11,
              "R7-U3: under-screen keys keep ev10/ev11");

}  // namespace remotekey
