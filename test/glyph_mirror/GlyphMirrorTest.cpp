// 41e host regression: the cross-page glyph mirror must serve a stored glyph
// on every later lookup, must never serve an entry from a different primary
// face (epoch), and must degrade to "not mirrored" instead of corrupting data
// when a slot or the probe window is full.
#include <gtest/gtest.h>

#include <cstring>
#include <vector>

#include "GlyphMirror.h"

using pushembedfont::GlyphMirror;

namespace {

struct Sample {
  std::vector<uint8_t> bmp;
  uint8_t w = 0, h = 0;
  uint16_t bytes = 0;
  int32_t adv = 0;
  int16_t left = 0, top = 0;
};

Sample makeSample(const uint8_t seed, const uint8_t w = 16, const uint8_t h = 16) {
  Sample s;
  s.w = w;
  s.h = h;
  s.bytes = static_cast<uint16_t>((static_cast<uint32_t>(w) * h + 3) / 4);
  s.bmp.resize(s.bytes);
  for (size_t i = 0; i < s.bmp.size(); ++i) s.bmp[i] = static_cast<uint8_t>(seed + i);
  s.adv = static_cast<int32_t>(w) << 4;
  s.left = 1;
  s.top = static_cast<int16_t>(h);
  return s;
}

bool storeSample(GlyphMirror& m, const uint8_t sizePx, const uint8_t style, const uint32_t cp, const Sample& s) {
  return m.store(sizePx, style, cp, s.bmp.data(), s.w, s.h, s.bytes, s.adv, s.left, s.top);
}

}  // namespace

TEST(GlyphMirror, EmptyBeforeAnyStore) {
  auto& m = GlyphMirror::instance();
  m.shutdown();
  GlyphMirror::Hit hit{};
  EXPECT_FALSE(m.lookup(16, 0, 0x4E00, hit));
  EXPECT_FALSE(m.enabled());
}

TEST(GlyphMirror, StoreThenHitReturnsExactBytes) {
  auto& m = GlyphMirror::instance();
  m.shutdown();
  const Sample s = makeSample(0x37);
  ASSERT_TRUE(storeSample(m, 16, 0, 0x7684, s));

  GlyphMirror::Hit hit{};
  ASSERT_TRUE(m.lookup(16, 0, 0x7684, hit));
  EXPECT_EQ(hit.w, s.w);
  EXPECT_EQ(hit.h, s.h);
  EXPECT_EQ(hit.bytes, s.bytes);
  EXPECT_EQ(hit.adv12_4, s.adv);
  EXPECT_EQ(hit.left, s.left);
  EXPECT_EQ(hit.top, s.top);
  ASSERT_NE(hit.bitmap, nullptr);
  EXPECT_EQ(0, std::memcmp(hit.bitmap, s.bmp.data(), s.bytes));
  EXPECT_EQ(m.count(), 1);
}

TEST(GlyphMirror, KeyIncludesSizeAndStyle) {
  auto& m = GlyphMirror::instance();
  m.shutdown();
  const Sample a = makeSample(1);
  const Sample b = makeSample(2);
  ASSERT_TRUE(storeSample(m, 16, 0, 0x4E00, a));
  ASSERT_TRUE(storeSample(m, 22, 0, 0x4E00, b));  // different pixel size
  ASSERT_TRUE(storeSample(m, 16, 1, 0x4E00, b));  // different style

  GlyphMirror::Hit hit{};
  ASSERT_TRUE(m.lookup(16, 0, 0x4E00, hit));
  EXPECT_EQ(hit.bitmap[0], a.bmp[0]);
  ASSERT_TRUE(m.lookup(22, 0, 0x4E00, hit));
  EXPECT_EQ(hit.bitmap[0], b.bmp[0]);
  ASSERT_TRUE(m.lookup(16, 1, 0x4E00, hit));
  EXPECT_EQ(hit.bitmap[0], b.bmp[0]);
  EXPECT_EQ(m.count(), 3);
}

TEST(GlyphMirror, OverwriteSameKeyRefreshes) {
  auto& m = GlyphMirror::instance();
  m.shutdown();
  const Sample first = makeSample(10);
  const Sample second = makeSample(90);
  ASSERT_TRUE(storeSample(m, 16, 0, 0x5B50, first));
  ASSERT_TRUE(storeSample(m, 16, 0, 0x5B50, second));

  GlyphMirror::Hit hit{};
  ASSERT_TRUE(m.lookup(16, 0, 0x5B50, hit));
  EXPECT_EQ(hit.bitmap[0], second.bmp[0]);
  EXPECT_EQ(m.count(), 1);  // refreshed in place, no second slot
}

TEST(GlyphMirror, EpochBumpHidesOldEntries) {
  auto& m = GlyphMirror::instance();
  m.shutdown();
  const Sample s = makeSample(0x11);
  ASSERT_TRUE(storeSample(m, 16, 0, 0x4E2D, s));

  GlyphMirror::Hit hit{};
  ASSERT_TRUE(m.lookup(16, 0, 0x4E2D, hit));

  m.bumpEpoch();
  EXPECT_FALSE(m.lookup(16, 0, 0x4E2D, hit));

  // Re-storing under the new epoch serves again (slot is reclaimed).
  ASSERT_TRUE(storeSample(m, 16, 0, 0x4E2D, s));
  ASSERT_TRUE(m.lookup(16, 0, 0x4E2D, hit));
  EXPECT_EQ(m.count(), 1);
}

TEST(GlyphMirror, OversizeBitmapIsRejectedNotTruncated) {
  auto& m = GlyphMirror::instance();
  m.shutdown();
  // 64x64 at 2bpp = 1024 B > kSlotBytes (640).
  const Sample s = makeSample(5, 64, 64);
  ASSERT_GT(s.bytes, GlyphMirror::kSlotBytes);
  EXPECT_FALSE(storeSample(m, 16, 0, 0x9A84, s));
  GlyphMirror::Hit hit{};
  EXPECT_FALSE(m.lookup(16, 0, 0x9A84, hit));
}

TEST(GlyphMirror, ManyDistinctGlyphsStayRetrievable) {
  auto& m = GlyphMirror::instance();
  m.shutdown();
  constexpr uint32_t kCount = 1200;  // below kSlots; no probe-window pressure
  for (uint32_t i = 0; i < kCount; ++i) {
    const Sample s = makeSample(static_cast<uint8_t>(i));
    ASSERT_TRUE(storeSample(m, 16, 0, 0x4E00u + i, s));
  }
  GlyphMirror::Hit hit{};
  for (uint32_t i = 0; i < kCount; i += 37) {
    ASSERT_TRUE(m.lookup(16, 0, 0x4E00u + i, hit)) << "cp " << i;
    EXPECT_EQ(hit.bitmap[0], makeSample(static_cast<uint8_t>(i)).bmp[0]) << "cp " << i;
  }
  EXPECT_LE(m.count(), GlyphMirror::kSlots);
}

TEST(GlyphMirror, ShutdownReleasesAndResets) {
  auto& m = GlyphMirror::instance();
  m.shutdown();
  const Sample s = makeSample(3);
  ASSERT_TRUE(storeSample(m, 16, 0, 0x5929, s));
  m.shutdown();
  GlyphMirror::Hit hit{};
  EXPECT_FALSE(m.lookup(16, 0, 0x5929, hit));
  EXPECT_FALSE(m.enabled());
  EXPECT_EQ(m.count(), 0);
}
