#pragma once

// ---------------------------------------------------------------------------
// R7-U1 — remote page geometry, anchored to the VISIBLE AREA, not to 480x800.
//
// Calibration (source-derived, no guessing):
//   BoardConfig EEGO_A4        = 768 x 552 native  (BoardConfig.h:1563)
//   GfxRenderer Portrait        = rotate 90 deg    -> logical 552 x 768
//   getScreenWidth()            = panelHeight = 552 (GfxRenderer.cpp:1978)
//   gslCalibrate screenX/Y      = 0..551 / 0..767  (InputManager.cpp:2096)
// Every other activity already lays out on 552x768. The remote page was the
// only screen written for 480x800, which put its centre at x=240 while the
// panel centre is x=276 — the "everything shifted left" bug in photo 30736.
//
// So the layout basis is kVisibleW=552 / kVisibleH=768. Nothing is derived by
// scaling a 480x800 table; the content block is re-centred on the real glass.
//
// Horizontal plan (552 wide):
//     66 .. 486   3x3 grid block (3 x 130 + 2 x 15 = 420), 66 px each side
//     96 .. 456   two pills (2 x 160 + 40 gutter = 360), 96 px each side
//    276          info text axis (552 / 2)
//
// Vertical plan (768 tall, red line 738):
//     40 -  90    header band, full width, chevron + title
//    110 - 530    3x3 grid, key 130x130, gap 15 both axes
//    560 - 600    two mode pills, 160x40, radius 20 (capsule)
//    616 - 736    five info lines, 24 px pitch
//    738          design red line (nothing may cross it)
//
// Hitbox rule: visual +/- 4 px, clamped to the visible area. Header band ends
// at 90, grid row 1's hit top starts at 106, so a 16 px dead band belongs to
// nobody (anti double-tap).
//
// This header is the SINGLE SOURCE OF TRUTH for the painter, the touch
// dispatcher and the host assertions — the three cannot drift.
// ---------------------------------------------------------------------------

#include <cstddef>

namespace remotelayout {

// --- Visible area (the glass) ---------------------------------------------
// These four are the ONLY origin/size values UI code may use. kVisibleX/Y are
// the buffer-space origin of the glass; both are 0 because the controller RAM
// is exactly the glass (768x552, no gate offset).
constexpr int kVisibleX = 0;
constexpr int kVisibleY = 0;
constexpr int kVisibleW = 552;
constexpr int kVisibleH = 768;

// Driver/logical buffer values, kept for diagnostics only. NOT a layout basis.
// Historic note: 480x800 came from EInkDisplay::DISPLAY_WIDTH/HEIGHT, which are
// the generic defaults; GfxRenderer::begin() overrides them at runtime with the
// board's 768x552 and Portrait rotation swaps them to 552x768. The old "800"
// was never this panel's height.
constexpr int kBufferW = 552;
constexpr int kBufferH = 768;

constexpr int kRedLine = 738;  // layout may not cross; enforced below

// --- Header: visual band 40-90, hit zone identical, full visible width ------
constexpr int kHeaderTop = 40;
constexpr int kHeaderVisualBottom = 90;
constexpr int kHeaderHitBottom = 90;

// --- 3x3 grid: 110..530, key 130x130, gap 15 -------------------------------
constexpr int kGridTop = 110;
constexpr int kGridBottom = 530;
constexpr int kCellW = 130;
constexpr int kCellH = 130;
constexpr int kColGap = 15;
constexpr int kRowGap = 15;
constexpr int kGridBlockW = 3 * kCellW + 2 * kColGap;  // 420
constexpr int kMarginX = kVisibleX + (kVisibleW - kGridBlockW) / 2;  // 66
constexpr int kColX[3] = {kMarginX, kMarginX + kCellW + kColGap, kMarginX + 2 * (kCellW + kColGap)};
constexpr int kRowTop[3] = {kGridTop, kGridTop + kCellH + kRowGap, kGridTop + 2 * (kCellH + kRowGap)};

// --- Two mode pills: 160x40 at y=560, radius 20 => capsule -----------------
constexpr int kPillTop = 560;
constexpr int kPillH = 40;
constexpr int kPillW = 160;
constexpr int kPillGutter = 40;
constexpr int kPillGroupW = 2 * kPillW + kPillGutter;                  // 360
constexpr int kPillVideoX = kVisibleX + (kVisibleW - kPillGroupW) / 2;  // 96
constexpr int kPillMouseX = kPillVideoX + kPillW + kPillGutter;         // 296

// --- Info band: five lines, 24 px pitch, 616..736 ---------------------------
constexpr int kInfoTop = 616;
constexpr int kInfoLines = 5;
constexpr int kInfoLineH = 24;
constexpr int kInfoH = kInfoLines * kInfoLineH;      // 120
constexpr int kTextCentreX = kVisibleX + kVisibleW / 2;  // 276
// Widest allowed line box: 20 px clear each side, sized for the rounded corners.
constexpr int kTextMaxW = kVisibleW - 40;             // 512

// --- Fonts (see RemoteActivity.cpp) ----------------------------------------
// R7-U1 §2: measurement and drawing must share one face. The Noto bitmap
// families (NOTOSANS_16/18) have no size-matched CJK tier: their glyph-miss
// path lands on the reader face, so CJK came out at ~30 px while getTextWidth()
// still measured the Latin subset — the overlap in 30736. UI_* are the chained
// faces (Latin bitmap -> builtin UI TTF variant at the SAME pt -> SD -> PUA),
// so measure == draw.
//   150 DPI raster: 12pt = 25px, 10pt = 21px.
//   title/key/pill = UI_12 (25 px em), info = UI_10 (21 px em, 24 px pitch).

// --- Corner radii (e-ink: 1 px stroke, generous radius, no shadow) ---------
constexpr int kRadiusCell = 16;
constexpr int kRadiusPill = 20;  // == kPillH/2

// ---------------------------------------------------------------------------
// R7-U2 — the ONE vertical-centring rule for text inside a box.
//
// drawText(fontId, x, y, ...) takes y as the TOP OF THE LINE BOX, not the
// baseline: GfxRenderer::drawText() computes
//     baseline = y + ascender(resolvedFace)
//                + (lineHeight(requestedFace) - lineHeight(resolvedFace)) / 2
// (the second term re-centres the line box when a Han string is redirected to
// the size-matched fallback face, see resolveTextFontId()).
//
// Numbers below are measured, not guessed (R7-U2 probe, 150 DPI => 25 px em):
//   ascender(UI 12pt vector face)   = 29   FreeType size->metrics.ascender
//   lineHeight(UI 12pt vector face) = 36   size->metrics.height
//   lineHeight(ubuntu_12 bitmap)    = 29   ubuntu_12_regular.advanceY
//   => baselineOffset = 29 + (29 - 36) / 2 = 26     (C++ truncates -7/2 to -3)
// Ink of the labels this page draws (模式：视频 / 模式：鼠标 / 上一 / 播放 /
// 音量+ ...), rasterised from assets/fonts/builtin.ttf at 25 px with the same
// MONO hinting the device uses (FT_LOAD_TARGET_MONO | FT_LOAD_FORCE_AUTOHINT):
//   ink top    = baseline - 22 .. -20   (envelope over all key/pill labels)
//   ink bottom = baseline +  0 .. + 2
//   ink centre = baseline - 10          (+/- 0.5 px per string)
// The previous arithmetic `top + (boxH - 25) / 2` ignored all of this and put
// the ink centre 3-4 px BELOW the box centre — the same 3-4 px in both the
// 130 px key and the 40 px capsule. The bias is identical, so it is invisible
// in the tall key and obvious in the capsule. photo 30739 measures exactly the
// same bias: 12 px of white above the ink, 5 px below, on both pills.
// Hence ONE function, two callers: key and pill cannot drift apart again, and
// neither can borrow a different rule later.
// ---------------------------------------------------------------------------
struct FaceInk {
  int baselineOffset;  // drawText y -> pen baseline
  int inkCentre;       // pen baseline -> ink centre (negative = above baseline)
  int inkTop;          // pen baseline -> ink top
  int inkBottom;       // pen baseline -> ink bottom
};

constexpr FaceInk kUi12Ink = {26, -10, -22, 2};

// y for drawText() so that the glyph INK lands centred in [boxTop, boxTop+boxH).
constexpr int centredTextY(int boxTop, int boxH, FaceInk ink) {
  return boxTop + boxH / 2 - ink.inkCentre - ink.baselineOffset;
}

// Both pills call this. The argument exists only so the two branches are
// explicit at the call site; a test pins them to the same value.
constexpr int pillTextY(bool mouse) {
  (void)mouse;
  return centredTextY(kPillTop, kPillH, kUi12Ink);
}

// --- Hot-zone expansion -----------------------------------------------------
constexpr int kHotPad = 4;

struct Rect {
  int x;
  int y;
  int w;
  int h;
};

constexpr int clampX(int v) { return v < kVisibleX ? kVisibleX : (v > kVisibleX + kVisibleW ? kVisibleX + kVisibleW : v); }
constexpr int clampY(int v) { return v < kVisibleY ? kVisibleY : (v > kVisibleY + kVisibleH ? kVisibleY + kVisibleH : v); }

// Grid hitbox: visual +/- 4, clamped to the visible area.
constexpr Rect gridHit(int row, int col) {
  const int vx = kColX[col];
  const int vy = kRowTop[row];
  const int x0 = clampX(vx - kHotPad);
  const int y0 = clampY(vy - kHotPad);
  const int x1 = clampX(vx + kCellW + kHotPad);
  const int y1 = clampY(vy + kCellH + kHotPad);
  return Rect{x0, y0, x1 - x0, y1 - y0};
}

// Header hitbox: full visible width, y = 40..90.
constexpr Rect headerHit() { return Rect{kVisibleX, kHeaderTop, kVisibleW, kHeaderHitBottom - kHeaderTop}; }

// Pill hitboxes: visual +/- 4, clamped to the visible area.
constexpr Rect pillHit(bool mouse) {
  const int vx = mouse ? kPillMouseX : kPillVideoX;
  const int x0 = clampX(vx - kHotPad);
  const int y0 = clampY(kPillTop - kHotPad);
  const int x1 = clampX(vx + kPillW + kHotPad);
  const int y1 = clampY(kPillTop + kPillH + kHotPad);
  return Rect{x0, y0, x1 - x0, y1 - y0};
}

constexpr bool inside(int x, int y, Rect r) {
  return x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h;
}

enum class Zone { None, Header, Grid, PillVideo, PillMouse };

// The exact hit test the firmware uses; tests call it too, so a coordinate
// edit that breaks a bound breaks both the build and the suite.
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
static_assert(kVisibleW == 552 && kVisibleH == 768, "R7-U1: visible area is 552x768");
static_assert(kVisibleX == 0 && kVisibleY == 0, "R7-U1: glass starts at buffer origin");
static_assert(kBufferW == kVisibleW && kBufferH == kVisibleH, "R7-U1: buffer matches glass");

static_assert(kHeaderTop == 40 && kHeaderVisualBottom == 90 && kHeaderHitBottom == 90, "R7-U1: header 40-90");
static_assert(kGridTop == 110 && kGridBottom == 530, "R7-U1: grid visual 110-530");
static_assert(kGridBlockW == 420, "R7-U1: grid block width 420");
static_assert(kMarginX == 66, "R7-U1: grid left margin (552-420)/2");
static_assert(kColX[0] == 66 && kColX[1] == 211 && kColX[2] == 356, "R7-U1: column x");
static_assert(kColX[0] + kCellW + kColGap == kColX[1], "R7-U1: col gap 0->1");
static_assert(kColX[1] + kCellW + kColGap == kColX[2], "R7-U1: col gap 1->2");
static_assert(kColX[2] + kCellW == 486, "R7-U1: right column edge 486");
static_assert(kColX[2] + kCellW + kHotPad <= kVisibleX + kVisibleW, "R7-U1: col 2 hit stays on glass");
static_assert(kRowTop[0] == 110 && kRowTop[1] == 255 && kRowTop[2] == 400, "R7-U1: row tops");
static_assert(kRowTop[0] + kCellH + kRowGap == kRowTop[1], "R7-U1: row gap 0->1");
static_assert(kRowTop[1] + kCellH + kRowGap == kRowTop[2], "R7-U1: row gap 1->2");
static_assert(kRowTop[2] + kCellH == kGridBottom, "R7-U1: last row bottom");

static_assert(kPillTop == 560 && kPillH == 40 && kPillW == 160, "R7-U1: pills 560-600, 160x40");
static_assert(kPillVideoX == 96 && kPillMouseX == 296, "R7-U1: pill x centred on 552");
static_assert(kPillVideoX + kPillW == 256 && kPillMouseX + kPillW == 456, "R7-U1: pill edges");
static_assert(kRadiusPill == kPillH / 2, "R7-U1: pill is a capsule");

static_assert(kInfoTop == 616 && kInfoLines == 5 && kInfoLineH == 24, "R7-U1: info 616 + 5x24");
static_assert(kInfoTop + kInfoH == 736, "R7-U1: info bottom 736");
static_assert(kInfoTop + kInfoH <= kRedLine, "R7-U1: info must not cross the 738 red line");
static_assert(kVisibleY + kVisibleH - (kInfoTop + kInfoH) == 32, "R7-U1: bottom margin 32 >= 30");
static_assert(kTextCentreX == 276, "R7-U1: text axis is the glass centre");
static_assert(kTextMaxW == 512, "R7-U1: line box 20 px clear each side");

// No overlap anywhere: every band ends with a gap before the next begins.
static_assert(kHeaderHitBottom < gridHit(0, 0).y, "R7-U1: header hit ends before grid hit");
static_assert(gridHit(0, 0).y - kHeaderHitBottom == 16, "R7-U1: 16px header dead band");
static_assert(kGridBottom + kHotPad < kPillTop - kHotPad, "R7-U1: grid hit clears pill hit");
static_assert(kPillTop + kPillH < kInfoTop, "R7-U1: pills clear info band");
static_assert(kGridBottom + kHotPad == 534 && kPillTop - kHotPad == 556, "R7-U1: 22px gap");

// Inside the visible area on every side (9 keys + 2 pills + header band).
static_assert(headerHit().x == kVisibleX && headerHit().w == kVisibleW, "R7-U1: header full width");
static_assert(gridHit(0, 0).x == 62 && gridHit(0, 0).y == 106, "R7-U1: grid hit origin");
static_assert(gridHit(0, 2).x + gridHit(0, 2).w == 490, "R7-U1: col 2 hit right edge 490");
static_assert(gridHit(2, 0).y + gridHit(2, 0).h == 534, "R7-U1: grid hit bottom 534");
static_assert(gridHit(2, 2).x + gridHit(2, 2).w <= kVisibleW, "R7-U1: grid x on glass");
static_assert(gridHit(2, 2).y + gridHit(2, 2).h <= kVisibleH, "R7-U1: grid y on glass");
static_assert(pillHit(false).x == 92 && pillHit(false).x + pillHit(false).w == 260, "R7-U1: video pill hit");
static_assert(pillHit(true).x == 292 && pillHit(true).x + pillHit(true).w == 460, "R7-U1: mouse pill hit");
static_assert(pillHit(true).x + pillHit(true).w <= kVisibleW, "R7-U1: pill x on glass");
static_assert(pillHit(true).y + pillHit(true).h == 604, "R7-U1: pill hit bottom 604");

// Behaviour anchors used by the dispatcher.
static_assert(hitTest(0, 40) == Zone::Header && hitTest(551, 89) == Zone::Header, "R7-U1: full-band header");
static_assert(hitTest(0, 90) == Zone::None && hitTest(551, 105) == Zone::None, "R7-U1: 90-106 dead band");
static_assert(gridCellAt(66, 110) == 0 && gridCellAt(356, 400) == 8, "R7-U1: grid map anchors");
static_assert(hitTest(pillHit(false).x + 1, pillHit(false).y + 1) == Zone::PillVideo, "R7-U1: video pill hit");
static_assert(hitTest(pillHit(true).x + 1, pillHit(true).y + 1) == Zone::PillMouse, "R7-U1: mouse pill hit");

// --- R7-U2: text centring (drawing layer only; no coordinate above moves) ---
static_assert(kUi12Ink.baselineOffset == 26, "R7-U2: UI_12 Han baseline = y + 29 + (29-36)/2");
static_assert(centredTextY(kPillTop, kPillH, kUi12Ink) == 564, "R7-U2: pill text y = 564");
static_assert(564 + kUi12Ink.baselineOffset + kUi12Ink.inkCentre == kPillTop + kPillH / 2,
              "R7-U2: pill ink centre == capsule centre 580");
static_assert(564 + kUi12Ink.baselineOffset + kUi12Ink.inkTop == 568, "R7-U2: pill ink top 568");
static_assert(564 + kUi12Ink.baselineOffset + kUi12Ink.inkBottom == 592, "R7-U2: pill ink bottom 592");
static_assert((564 + kUi12Ink.baselineOffset + kUi12Ink.inkTop) - kPillTop ==
                  (kPillTop + kPillH) - (564 + kUi12Ink.baselineOffset + kUi12Ink.inkBottom),
              "R7-U2: 8 px clear above the ink envelope, 8 px below");
static_assert(pillTextY(false) == pillTextY(true), "R7-U2: both pills share one text y");
static_assert(pillTextY(false) == 564, "R7-U2: pill text y stays 564 through the accessor");

// Same rule inside a 130 px key: ink envelope 163..187 in 110..240, 53 px each side.
static_assert(centredTextY(kRowTop[0], kCellH, kUi12Ink) == 159, "R7-U2: key text y = 159");
static_assert(159 + kUi12Ink.baselineOffset + kUi12Ink.inkCentre == kRowTop[0] + kCellH / 2,
              "R7-U2: key ink centre == cell centre");
static_assert((159 + kUi12Ink.baselineOffset + kUi12Ink.inkTop) - kRowTop[0] ==
                  (kRowTop[0] + kCellH) - (159 + kUi12Ink.baselineOffset + kUi12Ink.inkBottom),
              "R7-U2: key ink margins equal");

}  // namespace remotelayout
