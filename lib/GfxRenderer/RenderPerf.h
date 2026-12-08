#pragma once

#include <cstdint>

#if defined(ESP_PLATFORM)
#include <esp_timer.h>
#endif

// 41d-M: render-phase stopwatch. Pure observation — no branch, write or glyph
// decision depends on these counters, so enabling them cannot change a rendered
// byte. Host builds compile the calls to zero so unit tests stay deterministic.
//
// Buckets answer the only question this batch exists to answer: where do the
// ~700 ms of a Chinese page actually go?
//   rasterize  FreeType render + 2bpp pack, once per glyph fault
//   blit       packed glyph -> plane, glyphBitmap::draw
//   traverse   getGlyphMetrics per glyph, INCLUDING glyphs later culled by the
//              strip test (that ordering is one of the 41d-M candidates)
//
// 41f: three read-only additions, no behavioural change.
//   1. rasterize is split into `sd` (time spent inside the FT stream read
//      callback, i.e. waiting for outline bytes) and `ft` (the remainder:
//      FT_Load_Glyph + FT_Render_Glyph + quantiser). Who dominates decides
//      whether 41g preloads outlines or disables hinting/shrinks work.
//   2. every rasterize is attributed to the pass that asked for it
//      (prewarm / B/W / gray LSB / gray MSB), which exposes a glyph being
//      rasterised twice for the same page.
//   3. the hinting mode actually in force is recorded per rasterize.
namespace renderperf {

// 41f 2.5: which caller is currently faulting glyphs.
enum class Consumer : uint8_t { None = 0, Prewarm, RenderBW, RenderGrayLsb, RenderGrayMsb, kCount };

// 41f 2.2: hinting class of the rasterisation (bit index in Counters::hintMask).
enum class Hint : uint8_t { Unset = 0, None, Auto, Light, Native, kCount };

struct Counters {
  uint64_t rasterizeUs = 0;
  uint64_t blitUs = 0;
  uint64_t traverseUs = 0;
  uint32_t rasterizeCalls = 0;
  uint32_t blitCalls = 0;
  uint32_t traverseCalls = 0;
  uint32_t renders = 0;  // page->render invocations (B/W 1 + per-strip grays)
  uint32_t planes = 0;   // grayscale planes painted this page
  // 41f
  uint64_t sdUs = 0;                          // rasterize time spent in the SD/prefix read callback
  uint64_t consumerUs[5] = {};                // per Consumer
  uint32_t consumerCalls[5] = {};             // per Consumer
  uint32_t hintMask = 0;                      // bit per Hint seen this page
  uint64_t streamPrefixUs = 0;                // read callback: served from the PSRAM prefix (memcpy)
  uint64_t streamSdUs = 0;                    // read callback: went to the SD file
  uint32_t streamCalls = 0;                   // read callback: non-seek invocations
  uint32_t blkHits = 0;                       // 41g: SD-side reads served by a cached block
};

inline Counters& counters() {
  static Counters c;
  return c;
}

inline void reset() { counters() = Counters{}; }

inline uint32_t nowUs() {
#if defined(ESP_PLATFORM)
  return static_cast<uint32_t>(esp_timer_get_time());
#else
  return 0;
#endif
}

// ---- 41f 2.5: consumer attribution ------------------------------------------
// Nested (renderCharImpl inside a prewarm scope is not expected, but the scope
// restores the previous value regardless).
inline uint8_t& consumerSlot() {
  static uint8_t v = 0;
  return v;
}
inline Consumer currentConsumer() { return static_cast<Consumer>(consumerSlot()); }

struct ConsumerScope {
  uint8_t prev;
  explicit ConsumerScope(Consumer c) : prev(consumerSlot()) { consumerSlot() = static_cast<uint8_t>(c); }
  ~ConsumerScope() { consumerSlot() = prev; }
};

// ---- 41f 2.2: SD/stream read time -------------------------------------------
// Fed by the streamed-font read callback (SdCardFontSystem::prefixRead). The
// rasteriser snapshots this accumulator around a glyph render, so the delta is
// exactly the outline-fetch wait for that glyph.
inline uint32_t& sdAccum() {
  static uint32_t v = 0;
  return v;
}
inline void noteSdRead(uint32_t us) { sdAccum() += us; }
inline uint32_t sdReadTotal() { return sdAccum(); }

// Split of the callback time: `fromSd` = the range missed the PSRAM prefix and
// hit the SD file. Also feeds the cumulative total consumed by rasterize.
// 41g: a block-cache hit on the SD side of the read callback. Counted per read
// (not per byte) so the ratio against streamCalls is directly readable.
inline void noteBlockHit() { ++counters().blkHits; }

inline void noteStreamRead(uint32_t us, bool fromSd) {
  Counters& c = counters();
  ++c.streamCalls;
  if (fromSd)
    c.streamSdUs += us;
  else
    c.streamPrefixUs += us;
  noteSdRead(us);
}

// ---- 41f: rasterize, split ---------------------------------------------------
inline void addRasterizeSplit(uint32_t totalUs, uint32_t sdUs, Consumer consumer, Hint hint) {
  Counters& c = counters();
  c.rasterizeUs += totalUs;
  ++c.rasterizeCalls;
  if (sdUs > totalUs) sdUs = totalUs;  // clock wrap / nesting guard
  c.sdUs += sdUs;
  const auto ci = static_cast<uint8_t>(consumer);
  if (ci < static_cast<uint8_t>(Consumer::kCount)) {
    c.consumerUs[ci] += totalUs;
    ++c.consumerCalls[ci];
  }
  const auto hi = static_cast<uint8_t>(hint);
  if (hi < static_cast<uint8_t>(Hint::kCount)) c.hintMask |= (1u << hi);
}

// Existing call sites that have no split data (PIF1 expand+pack: zero SD wait,
// no FreeType hinting) keep this entry point.
inline void addRasterize(uint32_t us) {
  addRasterizeSplit(us, 0, currentConsumer(), Hint::Unset);
}

inline void addBlit(uint32_t us) {
  Counters& c = counters();
  c.blitUs += us;
  ++c.blitCalls;
}

inline void addTraverse(uint32_t us) {
  Counters& c = counters();
  c.traverseUs += us;
  ++c.traverseCalls;
}

inline void countRender() { ++counters().renders; }
inline void countPlane() { ++counters().planes; }

}  // namespace renderperf
