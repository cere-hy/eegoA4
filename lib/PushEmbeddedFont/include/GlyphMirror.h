#pragma once
// 41e — cross-page glyph mirror for the fallback chain.
//
// WHY THIS EXISTS (41e forensic result)
// ------------------------------------
// On the device the reader's primary face is a user-chosen SD vector face that
// carries no Han glyphs (the fallback sample held 的/一/是/在 even though
// builtin.ttf itself covers them — so the primary, not the subset, is the one
// missing them). Every Han glyph therefore enters secondary() and costs one
// FreeType rasterisation (~6 ms at 16 pt). The existing "hot table" that should
// absorb the second occurrence lives inside TtfEpdFont::Face and dies with that
// face:
//   * CjkFacePool keeps at most two faces (LRU) and the reader (16 pt), the
//     status bar (12 pt) and menus (8/10 pt) rotate through them, so the CJK
//     face is evicted and rebuilt several times per page;
//   * the SD reader face is reloaded by loadTtfFamily() on any size / registry
//     change, and load() flushes every glyph arena.
// Injecting into the primary face arena is therefore not a cache — it is a
// one-page scratch pad. This mirror is keyed by (pixel size, style, codepoint)
// and owned by this module, so no face eviction, rebuild or arena trim can
// drop it. A hit costs one memcpy into the target face, not a rasterisation.
//
// Bounds: fixed slot table + fixed bitmap slots in PSRAM, allocated lazily on
// the first store. When the table or a bitmap slot is full the entry is simply
// not mirrored — the calling chain still produces the glyph, so correctness is
// unaffected. Too-large glyphs (bigger than one slot) are not mirrored either.

#include <cstddef>
#include <cstdint>

namespace pushembedfont {

class GlyphMirror {
 public:
  static GlyphMirror& instance();

  // Result of a lookup. `bitmap` points into the mirror and stays valid until
  // that slot is overwritten (i.e. until the table wraps), which is far longer
  // than the caller needs: it is copied into the face arena immediately.
  struct Hit {
    const uint8_t* bitmap;
    uint8_t w;
    uint8_t h;
    uint16_t bytes;
    int32_t adv12_4;
    int16_t left;
    int16_t top;
  };

  // Key: pixel size of the producing face, style index, codepoint.
  bool lookup(uint8_t sizePx, uint8_t style, uint32_t cp, Hit& out) const;
  bool store(uint8_t sizePx, uint8_t style, uint32_t cp, const uint8_t* bmp2bit, uint8_t w, uint8_t h,
             uint16_t bytes, int32_t adv12_4, int16_t left, int16_t top);

  // Drop every entry but keep the PSRAM blocks (used on a font-family change
  // where a different face supplies the glyphs).
  void reset();

  // Invalidate every entry without touching memory. Called when the reader's
  // primary face changes family or point size: entries produced from the old
  // face must never be served for the new one. Entries are stamped with the
  // current epoch, so a bump is O(1).
  void bumpEpoch();
  uint32_t epoch() const { return epoch_; }

  // 41f diagnostics only: FNV-1a of the primary family name at the last epoch
  // bump, so a log line can show *which* family the mirror was built for.
  void setFamilyTag(uint32_t tag) { familyTag_ = tag; }
  uint32_t familyTag() const { return familyTag_; }

  // 41f: read-only per-page counters (2.3). `lookup` counts every probe,
  // `hit` the ones that resolved; `reject_full` a full probe window,
  // `reject_big` a glyph larger than one slot. None of these change what gets
  // cached or served.
  struct Stats {
    uint32_t store = 0;
    uint32_t lookup = 0;
    uint32_t hit = 0;
    uint32_t rejectFull = 0;
    uint32_t rejectBig = 0;
  };
  Stats stats() const { return stats_; }
  void resetStats() { stats_ = Stats{}; }
  // 41f: pixel size of the most recent probe (for the log line).
  uint8_t lastSizePx() const { return lastSizePx_; }

  // Release the PSRAM blocks. Called from SdCardFontSystem teardown.
  void shutdown();

  // Diagnostics.
  int count() const { return used_; }
  bool enabled() const { return slots_ != nullptr; }

  static constexpr int kSlots = 1536;
  static constexpr size_t kSlotBytes = 640;  // 2bpp: 50x50 = 625 B, covers 22 pt Han

 private:
  GlyphMirror() = default;
  ~GlyphMirror() = default;
  GlyphMirror(const GlyphMirror&) = delete;
  GlyphMirror& operator=(const GlyphMirror&) = delete;

  // Trivial on purpose: the table is memset to zero on allocation, which is
  // the "empty" state (stamp == 0). No default member initialisers here.
  struct Entry {
    uint32_t cp;
    uint32_t stamp;  // 0 = empty; monotonically increasing otherwise
    uint32_t epoch;  // face identity that produced this glyph
    uint16_t bytes;
    uint8_t sizePx;
    uint8_t style;
    uint8_t w;
    uint8_t h;
    int16_t left;
    int16_t top;
    int32_t adv12_4;
  };

  bool ensureAllocated() const;
  static uint32_t hashOf(uint8_t sizePx, uint8_t style, uint32_t cp);

  mutable Entry* entries_ = nullptr;
  mutable uint8_t* slots_ = nullptr;  // kSlots * kSlotBytes
  mutable int used_ = 0;
  uint32_t tick_ = 0;
  uint32_t epoch_ = 1;
  uint32_t familyTag_ = 0;      // 41f: diagnostic hash of the producing family
  mutable Stats stats_{};       // 41f: observation only, reset per page by the reader
  mutable uint8_t lastSizePx_ = 0;  // 41f: most recent probe size
};

}  // namespace pushembedfont
