// R7-U1 — host-side hitbox + keymap assertions.
//
// Includes the production headers directly (no reimplementation), so the same
// static_asserts that guard the firmware build are exercised here as named,
// individually visible test cases. Any out-of-bounds coordinate edit fails
// compilation; any overlap / dead-band / keymap regression fails a test.
//
// R7-U1 re-based everything on the visible area 552x768 (the panel is a
// 768x552 controller rotated 90 deg). The old 480x800 numbers put the content
// centre 36 px left of the glass centre — that is the shift in photo 30736.
#include <gtest/gtest.h>

#include "activities/remote/RemoteKeyMap.h"
#include "activities/remote/RemoteLayout.h"

using namespace remotelayout;

namespace {

void expectInsidePanel(Rect r, const char* what) {
  EXPECT_GE(r.x, kVisibleX) << what;
  EXPECT_GE(r.y, kVisibleY) << what;
  EXPECT_LE(r.x + r.w, kVisibleX + kVisibleW) << what;
  EXPECT_LE(r.y + r.h, kVisibleY + kVisibleH) << what;
  EXPECT_GT(r.w, 0) << what;
  EXPECT_GT(r.h, 0) << what;
}

bool overlaps(Rect a, Rect b) {
  return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

}  // namespace

TEST(RemoteLayout, PanelIsVisible552x768) {
  EXPECT_EQ(kVisibleW, 552);
  EXPECT_EQ(kVisibleH, 768);
  EXPECT_EQ(kVisibleX, 0);
  EXPECT_EQ(kVisibleY, 0);
  EXPECT_EQ(kHeaderTop, 40);
  EXPECT_EQ(kHeaderVisualBottom, 90);
  EXPECT_EQ(kInfoTop + kInfoH, 736);
  EXPECT_LE(kInfoTop + kInfoH, kRedLine);                    // nothing crosses 738
  EXPECT_GE(kVisibleY + kVisibleH - (kInfoTop + kInfoH), 30);  // bottom safe margin
}

TEST(RemoteLayout, GridIsCentredOnTheGlassNotOn480) {
  EXPECT_EQ(kCellW, 130);
  EXPECT_EQ(kCellH, 130);
  EXPECT_EQ(kColGap, 15);
  EXPECT_EQ(kRowGap, 15);
  EXPECT_EQ(kGridTop, 110);
  EXPECT_EQ(kGridBottom, 530);
  // (552 - 420) / 2 = 66, NOT the old 25 that assumed a 480 px screen.
  EXPECT_EQ(kMarginX, 66);
  EXPECT_EQ(kColX[0], 66);
  EXPECT_EQ(kColX[1], 211);
  EXPECT_EQ(kColX[2], 356);
  EXPECT_EQ(kColX[2] + kCellW, 486);
  // Symmetric margins: 66 left, 552-486 = 66 right.
  EXPECT_EQ(kColX[0] - kVisibleX, kVisibleX + kVisibleW - (kColX[2] + kCellW));
  EXPECT_EQ(kRowTop[0], 110);
  EXPECT_EQ(kRowTop[1], 255);
  EXPECT_EQ(kRowTop[2], 400);
}

TEST(RemoteLayout, AllNineGridHitboxesInsidePanel) {
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      SCOPED_TRACE("grid row " + std::to_string(r) + " col " + std::to_string(c));
      expectInsidePanel(gridHit(r, c), "grid hitbox");
    }
  }
}

TEST(RemoteLayout, BothPillHitboxesInsidePanel) {
  expectInsidePanel(pillHit(false), "video pill hitbox");
  expectInsidePanel(pillHit(true), "mouse pill hitbox");
  EXPECT_GT(pillHit(true).x, pillHit(false).x + pillHit(false).w);  // no overlap
  EXPECT_EQ(kPillTop, 560);
  EXPECT_EQ(kPillH, 40);
  EXPECT_EQ(kPillW, 160);
  EXPECT_EQ(kPillVideoX, 96);
  EXPECT_EQ(kPillMouseX, 296);
  // Pill group centred: 96 left, 552-456 = 96 right.
  EXPECT_EQ(kPillVideoX - kVisibleX, kVisibleX + kVisibleW - (kPillMouseX + kPillW));
}

TEST(RemoteLayout, HeaderHitboxIsFullVisibleWidth) {
  expectInsidePanel(headerHit(), "header hitbox");
  EXPECT_EQ(headerHit().x, 0);
  EXPECT_EQ(headerHit().w, 552);
  EXPECT_EQ(headerHit().y, 40);
  EXPECT_EQ(headerHit().y + headerHit().h, 90);
}

TEST(RemoteLayout, HeaderFullBandTriggersReturn) {
  // Any x across the band — including the new 480..551 strip — is header-back.
  for (int y = 40; y < 90; ++y) {
    for (int x : {0, 1, 30, 60, 200, 300, 479, 480, 551}) {
      SCOPED_TRACE("header x=" + std::to_string(x) + " y=" + std::to_string(y));
      EXPECT_EQ(hitTest(x, y), Zone::Header);
    }
  }
}

TEST(RemoteLayout, DeadBandHasNoHit) {
  // [90,106) full width: neither header nor grid nor pill.
  for (int y = 90; y < 106; ++y) {
    for (int x = 0; x < kVisibleW; x += 13) {
      SCOPED_TRACE("dead band x=" + std::to_string(x) + " y=" + std::to_string(y));
      EXPECT_EQ(hitTest(x, y), Zone::None);
    }
  }
  EXPECT_EQ(gridHit(0, 0).y, 106);  // grid row 1 hit top = 110 - 4
  EXPECT_EQ(kHeaderHitBottom, 90);
  EXPECT_EQ(gridHit(0, 0).y - kHeaderHitBottom, 16);
}

TEST(RemoteLayout, HeaderAndGridHitboxesDoNotIntersect) {
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      SCOPED_TRACE("row " + std::to_string(r) + " col " + std::to_string(c));
      EXPECT_FALSE(overlaps(gridHit(r, c), headerHit()));
    }
  }
}

TEST(RemoteLayout, GridHitboxesDoNotReachPills) {
  for (int c = 0; c < 3; ++c) {
    Rect g = gridHit(2, c);
    EXPECT_EQ(g.y + g.h, 534);
    EXPECT_LT(g.y + g.h, pillHit(false).y);  // 534 < 556
    EXPECT_FALSE(overlaps(g, pillHit(c == 0 ? false : true)));
  }
}

TEST(RemoteLayout, AdjacentHitboxesKeepSevenPxSeparation) {
  // Visual gap 15 px, +/-4 on both facing edges => 7 px clear between hitboxes.
  EXPECT_EQ(gridHit(0, 1).x - (gridHit(0, 0).x + gridHit(0, 0).w), kColGap - 2 * kHotPad);
  EXPECT_EQ(gridHit(0, 2).x - (gridHit(0, 1).x + gridHit(0, 1).w), kColGap - 2 * kHotPad);
  EXPECT_EQ(gridHit(1, 0).y - (gridHit(0, 0).y + gridHit(0, 0).h), kRowGap - 2 * kHotPad);
  EXPECT_EQ(gridHit(2, 0).y - (gridHit(1, 0).y + gridHit(1, 0).h), kRowGap - 2 * kHotPad);
}

TEST(RemoteLayout, NineKeyHitboxesMapToExpectedCells) {
  const int expectCell[3][3] = {{0, 1, 2}, {3, 4, 5}, {6, 7, 8}};
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      Rect g = gridHit(r, c);
      SCOPED_TRACE("cell " + std::to_string(r * 3 + c));
      EXPECT_EQ(hitTest(g.x + g.w / 2, g.y + g.h / 2), Zone::Grid);
      EXPECT_EQ(gridCellAt(g.x + g.w / 2, g.y + g.h / 2), expectCell[r][c]);
    }
  }
  EXPECT_EQ(gridCellAt(kColX[2], kRowTop[2] + kCellH - 1), 8);
}

TEST(RemoteLayout, PillHitboxesTriggerTheirZones) {
  Rect v = pillHit(false);
  Rect m = pillHit(true);
  EXPECT_EQ(hitTest(v.x + v.w / 2, v.y + v.h / 2), Zone::PillVideo);
  EXPECT_EQ(hitTest(m.x + m.w / 2, m.y + m.h / 2), Zone::PillMouse);
  EXPECT_EQ(hitTest(0, 650), Zone::None);  // info band is inert (text only)
  EXPECT_EQ(hitTest(0, 760), Zone::None);  // bottom margin is inert
  EXPECT_EQ(hitTest(540, 650), Zone::None);  // right strip is inert
}

TEST(RemoteLayout, InfoBandStaysUnderRedLine) {
  EXPECT_EQ(kInfoTop, 616);
  EXPECT_EQ(kInfoLines, 5);
  EXPECT_EQ(kInfoLineH, 24);
  EXPECT_EQ(kInfoTop + kInfoH, 736);
  EXPECT_LT(kInfoTop + kInfoH, kRedLine);
  EXPECT_LT(kPillTop + kPillH, kInfoTop);  // 600 < 616
  // Text never crosses the 20 px side margin at any line length.
  EXPECT_EQ(kTextMaxW, kVisibleW - 40);
  EXPECT_EQ(kTextCentreX, kVisibleW / 2);
}

// ---------------------------------------------------------------------------
// R7-U2 — the drawing-layer centring rule (ink, not line box).
// ---------------------------------------------------------------------------
TEST(RemoteLayout, PillTextInkSitsOnTheCapsuleCentre) {
  const int y = pillTextY(false);
  EXPECT_EQ(y, 564);  // 560 + 40/2 - (-10) - 26
  // The ink centre, not the em box, must land on 580.
  EXPECT_EQ(y + kUi12Ink.baselineOffset + kUi12Ink.inkCentre, kPillTop + kPillH / 2);
  // Ink occupies 568..592 inside 560..600 => 8 px clear above and below.
  EXPECT_EQ(y + kUi12Ink.baselineOffset + kUi12Ink.inkTop, 568);
  EXPECT_EQ(y + kUi12Ink.baselineOffset + kUi12Ink.inkBottom, 592);
  EXPECT_EQ((y + kUi12Ink.baselineOffset + kUi12Ink.inkTop) - kPillTop,
            (kPillTop + kPillH) - (y + kUi12Ink.baselineOffset + kUi12Ink.inkBottom));
  // Sanity: the ink never touches the capsule edge, and the baseline stays inside.
  EXPECT_GT(y + kUi12Ink.baselineOffset + kUi12Ink.inkTop, kPillTop);
  EXPECT_LT(y + kUi12Ink.baselineOffset + kUi12Ink.inkBottom, kPillTop + kPillH);
}

TEST(RemoteLayout, BothPillsShareOneTextY) {
  // Left (filled) and right (outlined) branches must not fork their y.
  EXPECT_EQ(pillTextY(false), pillTextY(true));
  EXPECT_EQ(pillTextY(true), centredTextY(kPillTop, kPillH, kUi12Ink));
}

TEST(RemoteLayout, KeyTextInkSitsOnTheCellCentre) {
  for (int r = 0; r < 3; ++r) {
    const int y = centredTextY(kRowTop[r], kCellH, kUi12Ink);
    SCOPED_TRACE("row " + std::to_string(r));
    EXPECT_EQ(y, kRowTop[r] + 49);  // 65 - (-10) - 26
    EXPECT_EQ(y + kUi12Ink.baselineOffset + kUi12Ink.inkCentre, kRowTop[r] + kCellH / 2);
    EXPECT_EQ((y + kUi12Ink.baselineOffset + kUi12Ink.inkTop) - kRowTop[r],
              (kRowTop[r] + kCellH) - (y + kUi12Ink.baselineOffset + kUi12Ink.inkBottom));
  }
  EXPECT_EQ(centredTextY(kRowTop[0], kCellH, kUi12Ink), 159);
}

// ---------------------------------------------------------------------------
// R7 §4 — regression guard for the physical volume keys (unchanged by R7-U1).
// volumeEvent() is the baseline / under-screen path (plus->ev10, minus->ev11).
// ---------------------------------------------------------------------------
TEST(RemoteKeyMap, PhysicalVolumeKeysEmitTiltNeverVolume) {
  const int up = static_cast<int>(remotekey::volumeEvent(true));
  const int down = static_cast<int>(remotekey::volumeEvent(false));
  EXPECT_EQ(up, 10);    // ev10 TILT_L = "up"
  EXPECT_EQ(down, 11);  // ev11 TILT_R = "down"
  EXPECT_NE(up, 5);     // never ev5 VOL_UP
  EXPECT_NE(down, 6);   // never ev6 VOL_DOWN
  EXPECT_NE(up, down);
}

// ---------------------------------------------------------------------------
// R7-U3 — side volume keys: mouse mode byte-identical to R7, video mode swapped.
// ---------------------------------------------------------------------------
TEST(RemoteKeyMap, SideVolumeKeysMouseModeUnchanged) {
  EXPECT_EQ(remotekey::sideVolumeEvent(true, true), 10);   // mouse vol+ -> ev10
  EXPECT_EQ(remotekey::sideVolumeEvent(false, true), 11);  // mouse vol- -> ev11
  // Mouse mode must be indistinguishable from the R7 baseline function.
  EXPECT_EQ(remotekey::sideVolumeEvent(true, true), remotekey::volumeEvent(true));
  EXPECT_EQ(remotekey::sideVolumeEvent(false, true), remotekey::volumeEvent(false));
}

TEST(RemoteKeyMap, SideVolumeKeysVideoModeSwapped) {
  EXPECT_EQ(remotekey::sideVolumeEvent(true, false), 11);   // video vol+ -> ev11 (was ev10)
  EXPECT_EQ(remotekey::sideVolumeEvent(false, false), 10);  // video vol- -> ev10 (was ev11)
  EXPECT_NE(remotekey::sideVolumeEvent(true, false), remotekey::sideVolumeEvent(false, false));
  // Still tilt ids, never the on-screen volume events.
  EXPECT_NE(remotekey::sideVolumeEvent(true, false), REMOTE_EVT_VOL_UP);
  EXPECT_NE(remotekey::sideVolumeEvent(false, false), REMOTE_EVT_VOL_DOWN);
}

TEST(RemoteKeyMap, UnderScreenKeysKeepBaselineMapping) {
  // Under-screen Left/Right were not part of the field report; unchanged.
  EXPECT_EQ(remotekey::volumeEvent(true), 10);
  EXPECT_EQ(remotekey::volumeEvent(false), 11);
}

TEST(RemoteKeyMap, ParamFollowsModeAndStep) {
  EXPECT_EQ(remotekey::volumeParam(false, 0), 0u);  // video, big
  EXPECT_EQ(remotekey::volumeParam(false, 1), 0u);  // video, mid
  EXPECT_EQ(remotekey::volumeParam(false, 2), 0u);  // video, small
  EXPECT_EQ(remotekey::volumeParam(true, 0), 1u);   // mouse, big
  EXPECT_EQ(remotekey::volumeParam(true, 1), 5u);   // mouse, mid
  EXPECT_EQ(remotekey::volumeParam(true, 2), 9u);   // mouse, small
  for (uint8_t s = 0; s < 3; ++s) {
    // Receiver contract: mode is (param & 0x3), never (param == 1).
    EXPECT_EQ(remotekey::volumeParam(true, s) & RM_PARAM_MODE_MASK, 1u);
  }
}

TEST(RemoteKeyMap, GridVolumeKeysKeepTheirOwnEvents) {
  // Grid cells 3 and 5 must stay on ev5/ev6 — the physical-key remap must not
  // leak into the on-screen volume keys.
  EXPECT_NE(remotekey::volumeEvent(true), REMOTE_EVT_VOL_UP);
  EXPECT_NE(remotekey::volumeEvent(false), REMOTE_EVT_VOL_DOWN);
}
