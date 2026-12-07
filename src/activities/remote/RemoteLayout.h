#pragma once

// ---------------------------------------------------------------------------
// R6 UI fix — real panel is 480x768, NOT the stale dimension cited from
// lib/Xtc/Xtc/XtcTypes.h:31-32 (that constant belongs to the XTC file format).
//
// Every coordinate below is written literally for 768; nothing is derived by
// scaling a stale table. This header is the SINGLE SOURCE OF TRUTH for
// both the firmware painter/touch dispatcher and the host-side hitbox tests.
//
// Hitbox rule (R6 §2 + user ruling): visual +/- 4 px, then clip any edge that
// would intrude into the header/grid dead band or run off the screen. The only
// current clip is grid row 1's top edge (88 -> 92); screen edges are a general
// clamp. Adjacent keys keep the full +/- 4 expansion (grid gap 8 px => the
// neighbouring hitboxes touch with no dead zone between keys).
// ---------------------------------------------------------------------------

#include <cstddef>

namespace remotelayout {

// Screen / status bar
constexpr int kScreenW = 480;
constexpr int kScreenH = 768;
constexpr int kStatusH = 44;

// Header: visual band 44-88, hit zone clipped to 44-86.
// The 2 px inset plus the 6 px gap up to grid row 1's clipped hitbox top (92)
// is the "no-man's land" that prevents header-back / key-1 cross firing.
constexpr int kHeaderTop = 44;
constexpr int kHeaderVisualBottom = 88;
constexpr int kHeaderHitBottom = 86;

// 3x3 grid: visual y = 92..498 (key 144x130, row gap 8).
//   92 + 130 = 222, +8 = 230; 230 + 130 = 360, +8 = 368; 368 + 130 = 498.
constexpr int kGridTop = 92;
constexpr int kGridBottom = 498;
constexpr int kCellW = 144;
constexpr int kCellH = 130;
constexpr int kColGap = 10;
constexpr int kRowGap = 8;
constexpr int kMarginX = 10;
constexpr int kColX[3] = {10, 164, 318};
constexpr int kRowTop[3] = {92, 230, 368};

// Two mode pills: visual region 516-568, pill box 180x40 at y=516.
constexpr int kPillRegionTop = 516;
constexpr int kPillRegionH = 52;
constexpr int kPillTop = 516;
constexpr int kPillH = 40;
constexpr int kPillW = 180;
constexpr int kPillVideoX = 40;
constexpr int kPillMouseX = kScreenW - 40 - kPillW;  // 260

// Info band: 574-700, four lines. Bottom whitespace 700-768 = 68 px.
constexpr int kInfoTop = 574;
constexpr int kInfoH = 126;

// Hot-zone expansion and clipping
constexpr int kHotPad = 4;
constexpr int kBufferTop = kHeaderHitBottom;   // 86
constexpr int kBufferBottom = kGridTop;        // 92

struct Rect {
  int x;
  int y;
  int w;
  int h;
};

constexpr int clampTo(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// Grid hitbox: visual +/- 4, then clip row 1's top to the dead-band edge and
// clamp all four sides to the physical panel.
constexpr Rect gridHit(int row, int col) {
  const int vx = kColX[col];
  const int vy = kRowTop[row];
  const int x0 = clampTo(vx - kHotPad, 0, kScreenW);
  const int y0 = row == 0 ? kBufferBottom : clampTo(vy - kHotPad, 0, kScreenH);
  const int x1 = clampTo(vx + kCellW + kHotPad, 0, kScreenW);
  const int y1 = clampTo(vy + kCellH + kHotPad, 0, kScreenH);
  return Rect{x0, y0, x1 - x0, y1 - y0};
}

// Header hitbox: full band width, y = 44..86 (42 px tall).
constexpr Rect headerHit() { return Rect{0, kHeaderTop, kScreenW, kHeaderHitBottom - kHeaderTop}; }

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
static_assert(kScreenW == 480 && kScreenH == 768, "R6: panel is 480x768");
static_assert(kStatusH == 44, "R6: status band");
static_assert(kHeaderTop == 44 && kHeaderVisualBottom == 88 && kHeaderHitBottom == 86,
              "R6: header visual 44-88, hit 44-86");
static_assert(kGridTop == 92 && kGridBottom == 498 && kGridBottom - kGridTop == 406,
              "R6: grid visual 92-498");
static_assert(kRowTop[0] == 92 && kRowTop[1] == 230 && kRowTop[2] == 368,
              "R6: row tops");
static_assert(kRowTop[0] + kCellH + kRowGap == kRowTop[1], "R6: row gap 0->1");
static_assert(kRowTop[1] + kCellH + kRowGap == kRowTop[2], "R6: row gap 1->2");
static_assert(kRowTop[2] + kCellH == kGridBottom, "R6: last row bottom");
static_assert(kColX[0] == 10 && kColX[1] == 164 && kColX[2] == 318,
              "R6: column x");
static_assert(kColX[0] + kCellW + kColGap == kColX[1], "R6: col gap 0->1");
static_assert(kColX[1] + kCellW + kColGap == kColX[2], "R6: col gap 1->2");
static_assert(kPillRegionTop == 516 && kPillRegionH == 52 && kPillTop == 516 && kPillH == 40,
              "R6: pills 516-568 (box 180x40)");
static_assert(kPillMouseX == 260, "R6: mouse pill x");
static_assert(kInfoTop == 574 && kInfoH == 126 && kInfoTop + kInfoH == 700,
              "R6: info 574-700");
static_assert(kScreenH - (kInfoTop + kInfoH) == 68, "R6: bottom margin 68 >= 30");
static_assert(kGridBottom + kHotPad < kPillRegionTop - kHotPad,
              "R6: grid hitbox must not reach pill hitbox");
static_assert(kHeaderHitBottom < gridHit(0, 0).y,
              "R6: header hit must end before grid row 1 hit begins");
static_assert(gridHit(0, 0).y - kHeaderHitBottom >= 4, "R6: >=4px dead band");
static_assert(headerHit().x == 0 && headerHit().w == kScreenW, "R6: header full width");
static_assert(gridHit(0, 0).x >= 0 && gridHit(0, 2).x + gridHit(0, 2).w <= kScreenW,
              "R6: grid x in panel");
static_assert(gridHit(0, 0).y >= 0 && gridHit(2, 0).y + gridHit(2, 0).h <= kScreenH,
              "R6: grid y in panel");
static_assert(pillHit(false).x >= 0 && pillHit(true).x + pillHit(true).w <= kScreenW,
              "R6: pill x in panel");
static_assert(pillHit(false).y >= 0 && pillHit(false).y + pillHit(false).h <= kScreenH,
              "R6: pill y in panel");
static_assert(hitTest(0, 44) == Zone::Header && hitTest(479, 85) == Zone::Header,
              "R6: full-band header return");
static_assert(hitTest(0, 86) == Zone::None && hitTest(479, 91) == Zone::None,
              "R6: 86-92 dead band");
static_assert(gridHit(0, 0).y == 92, "R6: row 1 hit top clipped to 92");
static_assert(gridCellAt(10, 92) == 0 && gridCellAt(318, 368) == 8,
              "R6: grid event map anchors");
static_assert(hitTest(pillHit(false).x + 1, pillHit(false).y + 1) == Zone::PillVideo,
              "R6: video pill hit");
static_assert(hitTest(pillHit(true).x + 1, pillHit(true).y + 1) == Zone::PillMouse,
              "R6: mouse pill hit");

}  // namespace remotelayout
