#pragma once
// 41f — glyph-path attribution counters. Observation only.
//
// Two questions this batch must answer with data instead of inference:
//   2.1  When a Han page spends 200 ms+ in faultGlyph(), is the glyph coming
//        out of the face arena (hot) or is the face's own FreeType cmap
//        supplying it (which means the GlyphMirror never runs, because the
//        mirror is only consulted after the primary cmap reports gid 0)?
//   2.4  Inside one chapter, with no font/size switch, does flushFace() run
//        anyway? Every flush zeroes the face arena, so a hidden caller there
//        would explain why injected glyphs never survive a page turn.
//
// All counters are per-page (reset from the reader at page start) and compile
// to nothing on host builds, where the glyph path is exercised by unit tests
// that must stay byte-deterministic.

#include <cstdint>

#if defined(ESP_PLATFORM)

namespace glyphdiag {

// ---- 2.1 faultGlyph attribution ---------------------------------------------
struct FaultStat {
  const char* face;   // TtfEpdFont::diagTag() of the face that was faulted
  uint32_t calls;     // every faultGlyph() entry
  uint32_t arenaHit;  // served from the face's sorted cps table (no FreeType)
  uint32_t gid0;      // its own cmap had no glyph (gid == 0)
  uint32_t raster;     // reached rasterizeGlyph26_6
};

constexpr int kMaxFaces = 6;

struct FaultTable {
  FaultStat rows[kMaxFaces];
  int n;
};

inline FaultTable& faultTable() {
  static FaultTable t{};
  return t;
}

inline void resetPage() {
  FaultTable& t = faultTable();
  for (int i = 0; i < kMaxFaces; ++i) t.rows[i] = FaultStat{};
  t.n = 0;
}

inline FaultStat& faultSlot(const char* face) {
  FaultTable& t = faultTable();
  const char* tag = face ? face : "?";
  for (int i = 0; i < t.n; ++i) {
    const char* a = t.rows[i].face;
    // Tag literals are static; compare by pointer first, then content.
    if (a == tag) return t.rows[i];
    bool same = a && tag;
    for (int k = 0; same && (a[k] || tag[k]); ++k) same = a[k] == tag[k];
    if (same) return t.rows[i];
  }
  if (t.n >= kMaxFaces) return t.rows[kMaxFaces - 1];
  FaultStat& s = t.rows[t.n++];
  s.face = tag;
  return s;
}

inline void noteFault(const char* face, bool arenaHit, bool gidZero, bool rasterized) {
  FaultStat& s = faultSlot(face);
  ++s.calls;
  if (arenaHit) ++s.arenaHit;
  if (gidZero) ++s.gid0;
  if (rasterized) ++s.raster;
}

// Split entry points: faultGlyph() counts the call once on entry, then marks
// whichever exit it took. Keeping them separate avoids double-counting calls.
inline void faultEnter(const char* face) { ++faultSlot(face).calls; }
inline void faultArenaHit(const char* face) { ++faultSlot(face).arenaHit; }
inline void faultGid0(const char* face) { ++faultSlot(face).gid0; }
inline void faultRaster(const char* face) { ++faultSlot(face).raster; }

inline const FaultTable& faults() { return faultTable(); }

// ---- 2.4 flushFace provenance -----------------------------------------------
// Ordered to match the required line: loadTtfFamily / sizeChange / unload are
// printed by name; the rest are counted as `unknown` and broken out afterwards
// so a hidden trim/mini flush cannot hide behind that bucket.
enum FlushSrc : uint8_t {
  kFlushLoadFamily = 0,  // TtfEpdFont::load() — family or point size reload
  kFlushSizeChange,      // loadVariantOf() — style variant at a new size
  kFlushUnload,          // releaseResidentCaches() — memory-pressure release
  kFlushTrimTail,        // trimTail() — tail arena full
  kFlushMini,            // clearCache()/build() — a degraded (miniMetadataOnly) pass
  kFlushPrewarm,         // build() second pass after a mid-pass flush
  kFlushCount
};

inline uint32_t* flushCounters() {
  static uint32_t v[kFlushCount] = {};
  return v;
}

inline void noteFlush(FlushSrc src) {
  if (static_cast<uint8_t>(src) < kFlushCount) ++flushCounters()[static_cast<uint8_t>(src)];
}

inline uint32_t flushCount(FlushSrc src) { return flushCounters()[static_cast<uint8_t>(src)]; }

}  // namespace glyphdiag

#else  // !ESP_PLATFORM — compile to nothing

namespace glyphdiag {

struct FaultStat {
  const char* face;
  uint32_t calls;
  uint32_t arenaHit;
  uint32_t gid0;
  uint32_t raster;
};
constexpr int kMaxFaces = 6;
struct FaultTable {
  FaultStat rows[kMaxFaces];
  int n;
};
enum FlushSrc : uint8_t {
  kFlushLoadFamily = 0,
  kFlushSizeChange,
  kFlushUnload,
  kFlushTrimTail,
  kFlushMini,
  kFlushPrewarm,
  kFlushCount
};

inline void resetPage() {}
inline void noteFault(const char*, bool, bool, bool) {}
inline void faultEnter(const char*) {}
inline void faultArenaHit(const char*) {}
inline void faultGid0(const char*) {}
inline void faultRaster(const char*) {}
inline void noteFlush(FlushSrc) {}
inline const FaultTable& faults() {
  static FaultTable t{};
  return t;
}
inline uint32_t flushCount(FlushSrc) { return 0; }

}  // namespace glyphdiag

#endif  // ESP_PLATFORM
