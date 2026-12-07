#pragma once

// ---------------------------------------------------------------------------
// R7 — remote page geometry for the 480x800 panel.
//
// Every constant below is written LITERALLY for 800 and never derived by
// scaling another table. (The 800 quoted from lib/Xtc/Xtc/XtcTypes.h:31-32 is
// the XTC file-format height; the visible panel is 800 tall either way, and
// 746 is the lowest ink on the page — 54 px above the physical bottom.)
//
// Vertical plan:
//     40 -  90   header band, full width, chevron + title
//    110 - 530   3x3 grid, key 130x130, gap 15 both axes
//    560 - 600   two mode pills, 160x40, radius 20 (capsule)
//    626 - 746   five info lines, 24 px pitch, centred on x = 240
//    750         design red line (nothing may cross it)
//
// Hitbox rule: visual +/- 4 px on all four sides, clamped to the panel.
// Unlike R6 there is no clipped edge: the header band ends at 90 and grid row
// 1's hit top starts at 106, leaving a 16 px dead band that belongs to nobody.
//
// This header is the SINGLE SOURCE OF TRUTH for the firmware painter, the
// touch dispatcher and the host-side assertions — painter and dispatcher
// cannot drift because both read these constants.
// ---------------------------------------------------------------------------

#include <cstddef>

namespace remotelayout {

// Panel
constexpr int kScreenW = 480;
constexpr int kScreenH = 800;
constexpr int kRedLine = 750;  // layout may not cross; enforced below

// Header: visual band 40-90. The hit zone is the same band (full width).
constexpr int kHeaderTop = 40;
constexpr int kHeaderVisualBottom = 90;
constexpr int kHeaderHitBottom = 90;

// 3x3 grid: visual 110..530, key 130x130, gap 15.
//   110 + 130 = 240, +15 = 255; 255 + 130 = 385, +15 = 400; 400 + 130 = 530.
constexpr int kGridTop = 110;
constexpr int kGridBottom = 530;
constexpr int kCellW = 130;
constexpr int kCellH = 130;
constexpr int kColGap = 15;
constexpr int kRowGap = 15;
constexpr int kMarginX = 25;
constexpr int kColX[3] = {25, 170, 315};
constexpr int kRowTop[3] = {110, 255, 400};

// Two mode pills: box 160x40 at y=560, radius 20 => capsule.
// Left column 60..220, right column 260..420 (gutter 40, margins 60).
constexpr int kPillTop = 560;
constexpr int kPillH = 40;
constexpr int kPillW = 160;
constexpr int kPillVideoX = 60;
constexpr int kPillMouseX = 260;

// Info band: five lines at 24 px pitch, 626..746.
// Text is centred on kTextCentreX so the longest line (297 px) stays 91..388,
// well clear of the panel's rounded corners.
constexpr int kInfoTop = 626;
constexpr int kInfoLines = 5;
constexpr int kInfoLineH = 24;
constexpr int kInfoH = kInfoLines * kInfoLineH;  // 120
constexpr int kTextCentreX = kScreenW / 2;       // 240

// Corner radii (e-ink: 1 px stroke, generous radius, no shadow)
constexpr int kRadiusCell = 16;
constexpr int kRadiusPill = 20;  // == kPillH/2

// Hot-zone expansion
constexpr int kHotPad = 4;

struct Rect {
  int x;
  int y;
  int w;
  int h;
};

constexpr int clampTo(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Grid hitbox: visual +/- 4, clamped to the panel.
constexpr Rect gridHit(int row, int col) {
  const int vx = kColX[col];
  const int vy = kRowTop[row];
  const int x0 = clampTo(vx - kHotPad, 0, kScreenW);
  const int y0 = clampTo(vy - kHotPad, 0, kScreenH);
  const int x1 = clampTo(vx + kCellW + kHotPad, 0, kScreenW);
  const int y1 = clampTo(vy + kCellH + kHotPad, 0, kScreenH);
  return Rect{x0, y0, x1 - x0, y1 - y0};
}

// Header hitbox: full band width, y = 40..90.
constexpr Rect headerHit() {
  return Rect{0, kHeaderTop, kScreenW, kHeaderHitBottom - kHeaderTop};
}

// Pill hitboxes: visual +/- 4, clamped to the panel.
constexpr Rect pillHit(bool mouse) {
  const int vx = mouse ? kPillMouseX : kPillVideoX;
  const int x0 = clampTo(vx - kHotPad, 0, kScreenW);
  const int y0 = clampTo(kPillTop - kHotPad, 0, kScreenH);
  const int x1 = clampTo(vx + kPillW + kHotPad, 0, kScreenW);
  const int y1 = clampTo(kPillTop + kPillH + kHotPad, 0, kScreenH);
  return Rect{x0, y0, x1 - x0, y1 - y0};
}

constexpr bool inside(int x, int y, Rect r) {
  return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

enum class Zone { None, Header, Grid, PillVideo, PillMouse };

// The exact same hit test the firmware uses. Tests call this too, so a
// coordinate edit that breaks a bound breaks both the build and the suite.
constexpr Zone hitTest(int x, int y) {
  if (inside(x, y, headerHit())) return Zone::Header;
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      if (inside(x, y, gridHit(r, c))) return Zone::Grid;
    }
  }
  if (inside(x, y, pillHit(false))) return Zone::PillVideo;
  if (inside(x, y, pillHit(true))) return Zone::PillMouse;
  return Zone::None;
}

constexpr int gridCellAt(int x, int y) {
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      if (inside(x, y, gridHit(r, c))) return r * 3 + c;
    }
  }
  return -1;
}

// ---------------------------------------------------------------------------
// Compile-time red lines. Any out-of-bounds / overlap edit fails the build.
// ---------------------------------------------------------------------------
static_assert(kScreenW == 480 && kScreenH == 800, "R7: panel is 480x800");
static_assert(kHeaderTop == 40 && kHeaderVisualBottom == 90 && kHeaderHitBottom == 90,
              "R7: header band 40-90");
static_assert(kGridTop == 110 && kGridBottom == 530, "R7: grid visual 110-530");
static_assert(kRowTop[0] == 110 && kRowTop[1] == 255 && kRowTop[2] == 400, "R7: row tops");
static_assert(kRowTop[0] + kCellH + kRowGap == kRowTop[1], "R7: row gap 0->1");
static_assert(kRowTop[1] + kCellH + kRowGap == kRowTop[2], "R7: row gap 1->2");
static_assert(kRowTop[2] + kCellH == kGridBottom, "R7: last row bottom");
static_assert(kColX[0] == kMarginX && kMarginX == 25, "R7: left margin 25");
static_assert(kColX[1] == 170 && kColX[2] == 315, "R7: column x");
static_assert(kColX[0] + kCellW + kColGap == kColX[1], "R7: col gap 0->1");
static_assert(kColX[1] + kCellW + kColGap == kColX[2], "R7: col gap 1->2");
static_assert(kColX[2] + kCellW == 445, "R7: right column edge 445");
static_assert(kPillTop == 560 && kPillH == 40 && kPillW == 160, "R7: pills 560-600, 160x40");
static_assert(kPillVideoX == 60 && kPillMouseX == 260, "R7: pill x");
static_assert(kPillVideoX + kPillW == 220 && kPillMouseX + kPillW == 420, "R7: pill edges");
static_assert(kRadiusPill == kPillH / 2, "R7: pill is a capsule");
static_assert(kInfoTop == 626 && kInfoLines == 5 && kInfoLineH == 24, "R7: info 626 + 5x24");
static_assert(kInfoTop + kInfoH == 746, "R7: info bottom 746");
static_assert(kInfoTop + kInfoH <= kRedLine, "R7: info must not cross the 750 red line");
static_assert(kScreenH - (kInfoTop + kInfoH) == 54, "R7: bottom margin 54 >= 30");
static_assert(kTextCentreX == 240, "R7: text axis");

// No overlap anywhere: every band ends with a gap before the next begins.
static_assert(kHeaderHitBottom < gridHit(0, 0).y, "R7: header hit ends before grid hit");
static_assert(gridHit(0, 0).y - kHeaderHitBottom == 16, "R7: 16px header dead band");
static_assert(kGridBottom + kHotPad < kPillTop - kHotPad, "R7: grid hit clears pill hit");
static_assert(kPillTop + kPillH < kInfoTop, "R7: pills clear info band");

// Inside the panel on every side.
static_assert(headerHit().x == 0 && headerHit().w == kScreenW, "R7: header full width");
static_assert(gridHit(0, 0).x >= 0 && gridHit(0, 2).x + gridHit(0, 2).w <= kScreenW,
              "R7: grid x in panel");
static_assert(gridHit(2, 0).y + gridHit(2, 0).h <= kScreenH, "R7: grid y in panel");
static_assert(gridHit(2, 0).y + gridHit(2, 0).h == 534, "R7: grid hit bottom 534");
static_assert(pillHit(false).x >= 0 && pillHit(true).x + pillHit(true).w <= kScreenW,
              "R7: pill x in panel");
static_assert(pillHit(true).y + pillHit(true).h <= kScreenH, "R7: pill y in panel");

// Behaviour anchors used by the dispatcher.
static_assert(hitTest(0, 40) == Zone::Header && hitTest(479, 89) == Zone::Header,
              "R7: full-band header return");
static_assert(hitTest(0, 90) == Zone::None && hitTest(479, 105) == Zone::None,
              "R7: 90-106 dead band");
static_assert(gridCellAt(25, 110) == 0 && gridCellAt(315, 400) == 8,
              "R7: grid event map anchors");
static_assert(hitTest(pillHit(false).x + 1, pillHit(false).y + 1) == Zone::PillVideo,
              "R7: video pill hit");
static_assert(hitTest(pillHit(true).x + 1, pillHit(true).y + 1) == Zone::PillMouse,
              "R7: mouse pill hit");

}  // namespace remotelayout
