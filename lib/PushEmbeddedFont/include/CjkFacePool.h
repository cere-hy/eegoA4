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
// Slot policy: two faces max (LRU). A single slot would thrash on every page —
// body text is 14/16pt while the status bar and dictionary rows are 12pt, so a
// strict one-face cache would rebuild twice per page turn. Two slots keep the
// body face and the UI face resident; a third point size (8/10pt menus) evicts
// the least recently used one.
#include <cstddef>
#include <cstdint>

class TtfEpdFont;

namespace pushembedfont {

class CjkFacePool {
 public:
  static CjkFacePool& instance();

  // Returns the CJK face for `pt`, building it on first use for that size.
  // `src` only labels the log line ("push" | "sdcard" | "pool").
  // The returned pointer stays valid until that slot is evicted or shutdown().
  TtfEpdFont* faceFor(uint8_t pt, const char* src);

  // Drop every face. Called from SdCardFontSystem teardown.
  void shutdown();

  // Diagnostics: number of live faces (0..2).
  int liveFaces() const;

 private:
  static constexpr int kSlots = 2;
  struct Slot {
    TtfEpdFont* face = nullptr;
    uint8_t pt = 0;
    uint32_t lastUse = 0;
  };

  TtfEpdFont* build(uint8_t pt, const char* src);
  void release(Slot& s);

  Slot slots_[kSlots];
  uint32_t tick_ = 0;
  // Reuse is logged once per (pt) so a glyph-dense page cannot flood 115200 baud.
  uint8_t reuseLoggedPt_ = 0;
};

}  // namespace pushembedfont
