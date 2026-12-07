// 41c-R1 — AdaptiveRefreshPolicy state machine, full path coverage.
#include "activities/reader/AdaptiveRefreshPolicy.h"

#include <gtest/gtest.h>

using P = reader::AdaptiveRefreshPolicy;

namespace {
// Arm a refine via a page turn, idle out the delay, run it with the outcome.
void refine(P& p, uint32_t& t, bool interrupted) {
  p.onPageTurn(t);
  t += p.refineDelayMs();
  ASSERT_TRUE(p.shouldRefine(t));
  p.beginRefine(t);
  p.endRefine(interrupted);
}
}  // namespace

TEST(AdaptiveRefreshPolicy, InactiveDoesNothing) {
  P p;
  p.onPageTurn(1000);
  EXPECT_FALSE(p.shouldRefine(5000));
  EXPECT_FALSE(p.isActive());
}

TEST(AdaptiveRefreshPolicy, RefineFiresAfter300msIdle) {
  P p;
  p.onEnter();
  p.onPageTurn(1000);
  EXPECT_FALSE(p.shouldRefine(1000 + 299));
  EXPECT_TRUE(p.shouldRefine(1000 + 300));
  EXPECT_EQ(p.refineDelayMs(), 300u);
}

TEST(AdaptiveRefreshPolicy, NoRefineWhileRefiningOrAfter) {
  P p;
  p.onEnter();
  p.onPageTurn(0);
  p.beginRefine(300);
  EXPECT_FALSE(p.shouldRefine(1000));  // in flight
  p.endRefine(false);
  EXPECT_FALSE(p.shouldRefine(2000));  // pending cleared until next turn
}

TEST(AdaptiveRefreshPolicy, TenDraftsForceRefine) {
  P p;
  p.onEnter();
  uint32_t t = 0;
  for (int i = 0; i < 9; ++i) {
    p.onPageTurn(t);
    t += 50;  // faster than the 300 ms idle window
  }
  EXPECT_FALSE(p.shouldRefine(t));  // 9 drafts, idle too short
  p.onPageTurn(t);
  EXPECT_TRUE(p.shouldRefine(t));  // 10th forces, no idle needed
}

TEST(AdaptiveRefreshPolicy, TwoInterruptsBackOffTo600ms) {
  P p;
  p.onEnter();
  uint32_t t = 0;
  refine(p, t, true);
  t += 50;
  refine(p, t, true);
  EXPECT_EQ(p.refineDelayMs(), 600u);
  EXPECT_EQ(p.abortStreak(), 2u);
}

TEST(AdaptiveRefreshPolicy, FiveCleanRefinesRecoverTo300ms) {
  P p;
  p.onEnter();
  uint32_t t = 0;
  refine(p, t, true);
  t += 50;
  refine(p, t, true);
  ASSERT_EQ(p.refineDelayMs(), 600u);
  for (int i = 0; i < 5; ++i) {
    t += 600;
    refine(p, t, false);
  }
  EXPECT_EQ(p.refineDelayMs(), 300u);
  EXPECT_EQ(p.cleanStreak(), 5u);
}

TEST(AdaptiveRefreshPolicy, CleanResetsAbortStreak) {
  P p;
  p.onEnter();
  uint32_t t = 0;
  refine(p, t, true);  // abort 1
  t += 50;
  refine(p, t, false);  // clean: abort streak -> 0
  EXPECT_EQ(p.abortStreak(), 0u);
  t += 50;
  refine(p, t, true);  // abort 1 again, delay must stay 300
  EXPECT_EQ(p.refineDelayMs(), 300u);
}

TEST(AdaptiveRefreshPolicy, RefineResetsDraftStreak) {
  P p;
  p.onEnter();
  uint32_t t = 0;
  for (int i = 0; i < 4; ++i) {
    p.onPageTurn(t);
    t += 20;
  }
  EXPECT_EQ(p.draftStreak(), 4u);
  t += p.refineDelayMs();
  p.beginRefine(t);
  p.endRefine(false);
  EXPECT_EQ(p.draftStreak(), 0u);
}

TEST(AdaptiveRefreshPolicy, ExitResetsEverything) {
  P p;
  p.onEnter();
  uint32_t t = 0;
  refine(p, t, true);
  t += 50;
  refine(p, t, true);
  ASSERT_EQ(p.refineDelayMs(), 600u);
  p.onExit();
  EXPECT_FALSE(p.isActive());
  EXPECT_EQ(p.refineDelayMs(), 300u);
  EXPECT_EQ(p.abortStreak(), 0u);
  EXPECT_EQ(p.cleanStreak(), 0u);
  EXPECT_EQ(p.draftStreak(), 0u);
}

TEST(AdaptiveRefreshPolicy, ReenterAfterExitStartsClean) {
  P p;
  p.onEnter();
  p.onPageTurn(0);
  p.beginRefine(300);
  p.endRefine(false);
  p.onExit();
  p.onEnter();
  EXPECT_EQ(p.draftStreak(), 0u);
  EXPECT_FALSE(p.shouldRefine(1000));  // nothing armed since re-enter
}
