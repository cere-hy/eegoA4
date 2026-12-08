#pragma once
// 41d-6-d3 — process-wide CJK vector face holder.
//
// Before this, the embedded CJK face lived on SdCardFontSystem and was wired
// into two FallbackContexts only (PUSH reader / SD-vector reader). Any context
// that built its own chain — builtin UI faces at 8/10/12pt, dictionary and
// definition-card strings — had cjkFace == nullptr, so Chinese and IPA fell
// through to PIF1 or the placeholder box. The face is now resolved from here by
// point size, so every chain reaches it without per-path wiring.
//
// Slot policy: four faces max (LRU), with the reader's body size pinned.
// Before 41e two slots thrashed: body text is 14/16 pt, the status bar and
// dictionary rows are 12 pt, and menus/preview walk 8/10 pt — three or four
// sizes rotate through two slots, so the body face was evicted and rebuilt
// several times per page and every Han glyph on the page re-rasterised. Four
// slots cover the realistic size set; pin() additionally guarantees the reader
// body face is never the eviction victim while a book is open.
#include <cstddef>
#include <cstdint>

class TtfEpdFont;

namespace pushembedfont {

class CjkFacePool {
 public:
  static CjkFacePool& instance();

  // Returns the CJK face for `pt`, building it on first use for that size.
  // `src` is a retained diagnostic label ("push" | "sdcard" | "pool") kept for
  // API compatibility. The returned pointer stays valid until that slot is
  // evicted or shutdown().
  TtfEpdFont* faceFor(uint8_t pt, const char* src);

  // Drop every face. Called from SdCardFontSystem teardown.
  void shutdown();

  // 41e: mark one point size as never-evict (the reader's body size). 0 clears.
  // The pinned face still counts as a slot; eviction walks the others.
  void pin(uint8_t pt);
  void unpin();

  // Diagnostics: number of live faces (0..kSlots).
  int liveFaces() const;

 private:
  static constexpr int kSlots = 4;
  struct Slot {
    TtfEpdFont* face = nullptr;
    uint8_t pt = 0;
    uint32_t lastUse = 0;
  };

  TtfEpdFont* build(uint8_t pt, const char* src);
  void release(Slot& s);

  Slot slots_[kSlots];
  uint8_t pinnedPt_ = 0;
  uint32_t tick_ = 0;
};

}  // namespace pushembedfont
