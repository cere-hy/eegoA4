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
namespace renderperf {

struct Counters {
  uint64_t rasterizeUs = 0;
  uint64_t blitUs = 0;
  uint64_t traverseUs = 0;
  uint32_t rasterizeCalls = 0;
  uint32_t blitCalls = 0;
  uint32_t traverseCalls = 0;
  uint32_t renders = 0;  // page->render invocations (B/W 1 + per-strip grays)
  uint32_t planes = 0;   // grayscale planes painted this page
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

inline void addRasterize(uint32_t us) {
  Counters& c = counters();
  c.rasterizeUs += us;
  ++c.rasterizeCalls;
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
