// R6 UI fix — host-side hitbox assertions.
//
// Includes the production geometry header directly (no reimplementation), so
// the same static_asserts that guard the firmware build are exercised here as
// named, individually visible test cases. Any out-of-bounds coordinate edit
// fails compilation; any overlap/dead-band regression fails a test.
#include <gtest/gtest.h>

#include "activities/remote/RemoteLayout.h"

using namespace remotelayout;

namespace {

void expectInsidePanel(Rect r, const char* what) {
  EXPECT_GE(r.x, 0) << what;
  EXPECT_GE(r.y, 0) << what;
  EXPECT_LE(r.x + r.w, kScreenW) << what;
  EXPECT_LE(r.y + r.h, kScreenH) << what;
  EXPECT_GT(r.w, 0) << what;
  EXPECT_GT(r.h, 0) << what;
}

}  // namespace

TEST(RemoteLayout, PanelIs480x768) {
  EXPECT_EQ(kScreenW, 480);
  EXPECT_EQ(kScreenH, 768);
  EXPECT_EQ(kHeaderTop + (kHeaderVisualBottom - kHeaderTop), 88);
  EXPECT_EQ(kInfoTop + kInfoH, 700);
  EXPECT_GE(kScreenH - (kInfoTop + kInfoH), 30);  // bottom safe margin red line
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
}

TEST(RemoteLayout, HeaderHitboxIsFullBandInsidePanel) {
  expectInsidePanel(headerHit(), "header hitbox");
  EXPECT_EQ(headerHit().x, 0);
  EXPECT_EQ(headerHit().w, 480);
  EXPECT_EQ(headerHit().y, 44);
  EXPECT_EQ(headerHit().y + headerHit().h, 86);
}

TEST(RemoteLayout, HeaderFullBandTriggersReturn) {
  // Any x across the band, anywhere in y = 44..85, is a header-back tap.
  for (int y = 44; y < 86; ++y) {
    for (int x : {0, 1, 30, 60, 200, 300, 479}) {
      SCOPED_TRACE("header x=" + std::to_string(x) + " y=" + std::to_string(y));
      EXPECT_EQ(hitTest(x, y), Zone::Header);
    }
  }
}

TEST(RemoteLayout, DeadBandHasNoHit) {
  // [86,92) full width: neither header nor grid nor pill.
  for (int y = 86; y < 92; ++y) {
    for (int x = 0; x < 480; x += 13) {
      SCOPED_TRACE("dead band x=" + std::to_string(x) + " y=" + std::to_string(y));
      EXPECT_EQ(hitTest(x, y), Zone::None);
    }
  }
  EXPECT_EQ(gridHit(0, 0).y, 92);      // row 1 hit top clipped to buffer edge
  EXPECT_EQ(kHeaderHitBottom, 86);     // header hit bottom inset 2px from 88
}

TEST(RemoteLayout, HeaderAndGridHitboxesDoNotIntersect) {
  for (int r = 0; r < 3; ++r) {
    for (int c = 0; c < 3; ++c) {
      SCOPED_TRACE("row " + std::to_string(r) + " col " + std::to_string(c));
      Rect g = gridHit(r, c);
      Rect h = headerHit();
      const bool overlap = g.x < h.x + h.w && h.x < g.x + g.w && g.y < h.y + h.h && h.y < g.y + g.h;
      EXPECT_FALSE(overlap);
    }
  }
}

TEST(RemoteLayout, GridHitboxesDoNotReachPills) {
  for (int c = 0; c < 3; ++c) {
    Rect g = gridHit(2, c);
    EXPECT_LT(g.y + g.h, kPillRegionTop - kHotPad);
    EXPECT_LT(g.y + g.h, pillHit(false).y);
  }
}

TEST(RemoteLayout, AdjacentKeysTouchOrStayWithinGap) {
  // Row gap 8 px + +/-4 each side => vertically adjacent hitboxes touch exactly.
  EXPECT_EQ(gridHit(0, 0).y + gridHit(0, 0).h, gridHit(1, 0).y);
  EXPECT_EQ(gridHit(1, 0).y + gridHit(1, 0).h, gridHit(2, 0).y);
  // Column gap is 10 px (R6 §1), so a 2 px separation remains after +/-4 — no
  // overlap, and no larger-than-designed dead zone.
  EXPECT_EQ(gridHit(0, 1).x - (gridHit(0, 0).x + gridHit(0, 0).w), kColGap - 2 * kHotPad);
  EXPECT_EQ(gridHit(0, 2).x - (gridHit(0, 1).x + gridHit(0, 1).w), kColGap - 2 * kHotPad);
  EXPECT_GT(gridHit(0, 1).x, gridHit(0, 0).x + gridHit(0, 0).w);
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
  EXPECT_EQ(hitTest(0, 700), Zone::None);  // bottom whitespace is inert
}
