#pragma once

// ---------------------------------------------------------------------------
// R7 §1 — physical volume keys carry Pico tilt semantics.
//
//   video mode (param 0)          mouse mode (param 1 | step<<2)
//   vol+  -> ev10 TILT_L  up-page   vol+  -> ev10 TILT_L  scroll up
//   vol-  -> ev11 TILT_R  down-page vol-  -> ev11 TILT_R  scroll down
//
// Direction anchoring: ev10 == left tilt == "up", ev11 == right tilt == "down",
// matching Pico's negative/positive angle convention. Physical vol+ is ev10,
// physical vol- is ev11 — never ev5/ev6. The on-screen volume keys (grid cells
// 3 and 5) keep ev5/ev6 untouched; those are a separate signal (volume/cursor).
//
// Kept header-only and constexpr so the host suite can assert the mapping
// without dragging in MappedInputManager or the display stack.
// ---------------------------------------------------------------------------

#include <remote_evt.h>

namespace remotekey {

// true = physical volume up (side Up key), false = physical volume down.
constexpr uint8_t volumeEvent(bool plus) { return plus ? REMOTE_EVT_TILT_L : REMOTE_EVT_TILT_R; }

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

}  // namespace remotekey
