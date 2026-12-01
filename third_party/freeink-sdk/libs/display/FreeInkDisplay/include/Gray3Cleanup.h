#pragma once

// 000-51x 41b-11 — Gray3 periodic cleanup, banded.
//
// The A4's periodic ghost cleanup is stock's "cleanup pair": the page is sent
// once with black and white swapped (middle kept), then sent again as the real
// page; both commits are Gray3 transitions, so only the pixels that differ from
// the level already on the glass are driven. The whole panel used to be
// inverted for one commit (~0.6 s of negative image).
//
// Nothing about the mechanism changes here — only how much of the frame the
// inversion covers. The panel is cut into kBandCount equal row bands; each
// periodic cleanup inverts ONE band. Rows outside the band carry their true
// value in BOTH commits, so their level never changes and nothing outside the
// band is visibly disturbed. Over a window of kIntervalPages * kBandCount page
// turns every band is inverted exactly once, so the cleaned area per window —
// and therefore the ghost ceiling — is identical to today's full-panel pass.
//
// Both constants are compile-time and live here alone: the driver reads the
// band geometry, the reader reads the page cadence, and the host test derives
// the row mask from the same two numbers.

#include <stdint.h>

namespace freeink {
namespace gray3cleanup {

// K — row bands per panel. 552 rows / 3 = 184 rows (17,664 B) per band.
constexpr int kBandCount = 3;
// C — page turns between two cleanups. 15 pages = one full sweep.
constexpr int kIntervalPages = 5;

// Selector for the next cleanup commit.
constexpr int kFullPanel = -1;  // invert the whole panel (manual refresh, boot)
constexpr int kNoCleanup = -2;  // commit the page only, no invert pair at all

constexpr int bandBegin(const int band, const int height) { return height * band / kBandCount; }
constexpr int bandEnd(const int band, const int height) { return height * (band + 1) / kBandCount; }

// True when `band` is a valid band index for this selector.
constexpr bool isBand(const int band) { return band >= 0 && band < kBandCount; }

}  // namespace gray3cleanup
}  // namespace freeink
