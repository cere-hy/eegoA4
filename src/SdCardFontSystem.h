#pragma once

#include <Epub/blocks/TextBlock.h>
#include <HalStorage.h>  // HalFile (kept open for streamed TTFs)
#include <PushEmbeddedFont.h>  // S3c+ FallbackContext (per-face tier③ pointer)
#include <SdCardFontManager.h>
#include <SdCardFontRegistry.h>
#include <VectorFontSupport.h>

#if CROSSPOINT_VECTOR_FONTS
#include <FontMap.h>    // S3cPF6 load-time codepoint->advanceWidth map
#include <FontPsram.h>  // PsramVector for resident TTF bytes
#endif

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class GfxRenderer;
class TtfEpdFont;

/// Facade that owns the SD card font registry, manager, and resolver logic.
/// Hides implementation details behind a single begin() + ensureLoaded() API.
class SdCardFontSystem {
 public:
  // Constructor and destructor are out-of-line (defined in the .cpp where
  // TtfEpdFont is a complete type) so the std::unique_ptr<TtfEpdFont> member
  // can be constructed/destroyed with only a forward declaration visible here.
  SdCardFontSystem();
  ~SdCardFontSystem();
  SdCardFontSystem(const SdCardFontSystem&) = delete;
  SdCardFontSystem& operator=(const SdCardFontSystem&) = delete;
  /// Discover SD card fonts and load user's saved selection. Call once during setup.
  void begin(GfxRenderer& renderer);

  /// Ensure the correct SD font family is loaded for the current settings.
  /// Call before entering the reader or after settings change.
  /// Also re-discovers if the registry has been marked dirty (e.g. by web upload).
  void ensureLoaded(GfxRenderer& renderer);

  /// Resolve an SD card font ID from family name + reader point size.
  /// Returns 0 if not found. Used by CrossPointSettings::getReaderFontId().
  int resolveFontId(const char* familyName, uint8_t pointSize) const;

  /// S3c: ensure the PUSH embedded font (resident builtin.ttf + PIF1 Han bitmap
  /// + SD fallback) is loaded at the current reader point size. Safe to call
  /// repeatedly; rebuilds only when the size changes. Returns its renderer font
  /// id (non-zero on success), or 0 on load failure. Only PUSH uses this font.
  int ensurePushFont(GfxRenderer& renderer);
  /// Renderer font id of the loaded PUSH font (0 = not loaded yet).
  int pushFontId() const { return pushFontId_; }

  /// 41e diagnostic: classify a renderer font id so the `reader font:` line can
  /// name the face instead of leaving a bare hash. Never used for control flow.
  const char* fontKindOf(int fontId) const;

  /// 41e diagnostic: probe 的/一/骄 (U+7684/U+4E00/U+9A84) against the face's own
  /// cmap and return how many are present (0..3); -1 when the id is not a
  /// vector face we hold. Pure cmap read: no rasterisation, no fallback.
  int hanCoverageOf(int fontId) const;

  // 000-40c1: builtin UI fallback font id for a given size slot (0 = not built).
  int builtinUiFontId(size_t idx) const { return idx < 3 ? builtinUiIds_[idx] : 0; }

  /// S3c+: Built-in (Fast) reuses the SAME resident embedded face as PUSH, so
  /// there is one handler chain and no second face. The fast id equals the push
  /// id; kept as a separate accessor for intent clarity at call sites.
  int fastFontId() const { return pushFontId_; }

  /// Access the registry (e.g. for settings UI to enumerate available fonts).
  const SdCardFontRegistry& registry() const { return registry_; }

  /// Non-const access to the registry (for FontInstaller).
  SdCardFontRegistry& registry() { return registry_; }

  /// Mark the registry as needing re-discovery.
  /// Thread-safe: can be called from the web server task.
  void markRegistryDirty() { registryDirty_.store(true, std::memory_order_release); }

  /// If the registry is dirty, re-scan the SD card now and clear the flag.
  /// Used by the web UI so uploaded/deleted fonts appear in the list
  /// without waiting for the reader activity to run ensureLoaded().
  void refreshIfDirty() {
    if (registryDirty_.exchange(false, std::memory_order_acquire)) {
      registry_.discover();
    }
  }

 private:
  // Load the active SD family at the built-in UI point sizes and register each
  // as a size-matched script fallback for the corresponding UI font, so book
  // titles/list rows in scripts the built-ins lack (CJK, Greek, Cyrillic, ...)
  // render at the same size as the surrounding Latin UI text. No-op when no SD
  // family is loaded. Safe to call repeatedly (sizes already loaded are
  // reused).
  void setupUiFallbacks(GfxRenderer& renderer);

#if CROSSPOINT_VECTOR_FONTS
  // --- Vector (.ttf/.otf) font path (FreeInkFont via TtfEpdFont) -------------
  // Load/refresh the selected TTF family at the current reader size, register
  // it with the renderer, and track it so ensureSdCardFontReady() rebuilds its
  // glyph set per page. registryWasDirty forces a reload even if unchanged.
  void loadTtfFamily(const SdCardFontFamilyInfo& family, GfxRenderer& renderer, bool registryWasDirty);
  // Unregister + free the active TTF font (and its UI-size fallbacks), if any.
  void unloadTtf(GfxRenderer& renderer);
  // Register the loaded TTF at each built-in UI size as a script fallback, so UI
  // text (book titles, list rows, menus, status bar) in scripts the built-in
  // fonts lack renders in the chosen TTF. Mirrors setupUiFallbacks for .cpfont.
  void setupTtfUiFallbacks(GfxRenderer& renderer);
  // Open one style source file (resident if small, streamed if large) into
  // ttfSources_[style]. Returns false on open/read failure.
  bool openTtfSource(uint8_t style, const std::string& path);
  // Register every present source with `font` (shared bytes / file handles).
  void addTtfSources(TtfEpdFont& font);
  // S3c-plus2: (re)wire the SD-vector reader face's fallback chain once both
  // `ttf_` and the embedded `pushTtf_` exist. Safe to call repeatedly; no-op
  // if either face is absent.
  void refreshSdVectorFallback();
  // Close/free all style sources.
  void freeTtfSources();
  // ReadFn for streamed sources: serves the PSRAM prefix cache first, SD after.
  static unsigned long prefixRead(void* ctx, unsigned long offset, unsigned char* buffer, unsigned long count);
#endif  // CROSSPOINT_VECTOR_FONTS

  // --- Sized variants of the reader font (CSS font-size, headings, drop caps) ---
  // Served to the renderer through FontVariantProvider. Variant ids derive from the
  // reader font id and point size, so ids cached in section files can be reloaded after
  // eviction or a reboot. Least recently used variants are evicted at the caps below.
  int resolveVariant(int fontId, float scale);
  bool loadVariant(int fontId);
  bool loadCpfontVariant(const SdCardFontFamilyInfo& family, uint8_t pointSize, int fontId);
  void unloadCpfonts(GfxRenderer& renderer);
  static int variantFontId(int readerFontId, uint8_t pointSize);

  struct CpfontVariant {
    int fontId;
    uint32_t lastUse;
  };
  static constexpr size_t MAX_CPFONT_VARIANTS = TextBlock::MAX_WORD_FONTS + 2;  // Inline, block, and drop-cap fonts.
  std::vector<CpfontVariant> cpfontVariants_;
  uint32_t variantClock_ = 0;
  GfxRenderer* renderer_ = nullptr;

  SdCardFontRegistry registry_;
  SdCardFontManager manager_;
  std::atomic<bool> registryDirty_{false};

#if CROSSPOINT_VECTOR_FONTS
  // One style source file. SMALL files are read fully into `bytes` (resident,
  // PSRAM when present); LARGE files stream from `file` (kept open) so a multi-MB
  // file never sits in RAM. All faces (reader + UI sizes) share these sources.
  struct TtfSource {
    // Resident form: the whole file. Streamed form: a PSRAM prefix cache of the
    // file head (cmap/loca/hmtx) — empty when PSRAM couldn't fund it.
    freeink::font::PsramVector<uint8_t> bytes;
    HalFile file;  // open handle (streamed form)
    bool streamed = false;
    unsigned long size = 0;
    bool present = false;

    // 41g: outline block cache. Every glyph byte below the PSRAM prefix is a
    // seek in a multi-MB file, and one Han glyph faults ~16-20 small reads.
    // Whole blocks in PSRAM collapse those into one load plus memcpy.
    // 41h: 4 KiB blocks — a Han glyph's glyf record is ~332 B median, 1.1 KiB
    // p99, so 4 KiB covers ~96% of glyphs entirely; 16 KiB blocks multiplied
    // the byte traffic ~45x and kept `fio.sd` high even at a 60% hit rate.
    // Lazily allocated (PSRAM only), LRU, capped by a process-wide budget so
    // four style sources can never pre-allocate more than a shared slice.
    //
    // 41k: 8 slots held only ~80 Han glyphs — one page plus carry-over — so a
    // page still paid for its own outline bytes over and over. The regular
    // source now keeps 256 blocks (1 MiB, the whole hot range of a
    // frequency-ordered font); the three secondary styles keep 8. Metadata
    // lives in PSRAM next to the data, so the internal heap sees no growth.
    struct BlockCache {
      static constexpr uint32_t kBlockBytes = 4u * 1024u;
      static constexpr int kMainBlocks = 256;  // reader body source: 1 MiB
      static constexpr int kUiBlocks = 8;      // bold/italic/bold-italic: 32 KiB
      // Set associativity once the table is large. A 256-entry direct-mapped
      // table at the load factor we drive it to would scan most of the array on
      // every miss, turning the fix into the bottleneck. 64 sets x 4 ways
      // bounds a lookup at 4 compares, and 256 consecutive 4 KiB blocks map
      // exactly four to a set, so the hot range fits with no conflict at all.
      static constexpr int kWays = 4;

      uint8_t* data = nullptr;
      uint32_t* block = nullptr;  // PSRAM: blockNo + 1; 0 = empty
      uint32_t* tick = nullptr;   // PSRAM: LRU stamp
      uint32_t* len = nullptr;    // PSRAM: valid bytes in that block
      int maxBlocks = kUiBlocks;
      int ways = kUiBlocks;  // 8 blocks stay fully associative = 41h behaviour
      int nSets = 1;
      uint32_t clock = 0;
      uint32_t hits = 0;    // served from a resident block (41g observation)
      uint32_t loads = 0;   // blocks fetched from SD
      void configure(int blocks);                                   // 41k: role picks the size
      bool ensure();                                                // lazy PSRAM alloc
      const uint8_t* find(uint32_t blockNo, uint32_t& outLen);       // nullptr on miss
      int acquire(uint32_t blockNo);                                // slot in blockNo's set
      uint8_t* at(int slot) { return data + static_cast<size_t>(slot) * kBlockBytes; }
      void commit(int slot, uint32_t blockNo, uint32_t bytes);
      void release();
    };
    BlockCache blocks;
  };

  // S3cPF6: build (or load from /.crosspoint/fontmap) the load-time
  // codepoint->advanceWidth map for the regular TTF source. Returns nullptr on
  // any failure — the caller then runs the ordinary fallback chain. Built once
  // per distinct file (keyed by path-tag + mtime + size), never on the draw path.
  std::shared_ptr<epd::FontMap> ensureFontMap(TtfSource& src, const std::string& keyTag);

  // 41g: SD-side read with the outline block cache in front. Falls back to a
  // direct file read whenever the cache is unavailable or a block load fails.
  static unsigned long blockRead(TtfSource& s, unsigned long offset, unsigned char* buffer, unsigned long count);

  // Active TTF font (at most one reader-size vector family loaded at a time).
  std::unique_ptr<TtfEpdFont> ttf_;
  // Up to 4 style sources: 0=regular (required), 1=bold, 2=italic, 3=bold-italic.
  TtfSource ttfSources_[4];
  std::string ttfFamily_;     // loaded vector family name ("" = none)
  int ttfFontId_ = 0;         // renderer font id for ttf_ (0 = none)
  uint8_t ttfPointSize_ = 0;  // size ttf_ was built at
  // UI-size TTF fallbacks (share ttfSources_); parallel to their renderer font ids.
  std::vector<std::unique_ptr<TtfEpdFont>> ttfUi_;
  std::vector<int> ttfUiIds_;

  // S3c PUSH embedded font: resident builtin.ttf (embed bytes, no SD), with
  // PIF1 Han bitmap + SD fallback installed as its secondary glyph source.
  // S3c+: this SAME face is the Built-in (Fast) reader font.
  std::unique_ptr<TtfEpdFont> pushTtf_;
  int pushFontId_ = 0;
  uint8_t pushPt_ = 0;
  // 41d-6-d3: the embedded CJK face moved to pushembedfont::CjkFacePool —
  // process-wide, keyed by point size, so builtin UI / dictionary /
  // definition-card chains reach it too. Contexts only carry cjkPt now; there
  // is no per-system owner left to keep in sync.
  // S3c+ per-face fallback state: tier③ points at the active SD (LXGW) face.
  // Lives as long as this system, so handler ctx never dangles before unload.
  pushembedfont::FallbackContext pushFallback_;
  // S3c-plus2: independent fallback ctx for the SD-VECTOR reader face (ttf_).
  // tier① = embedded builtin face, tier② = PIF1, tier③ = nullptr (self).
  // Kept separate from pushFallback_ so PUSH/FAST config is never overwritten.
  pushembedfont::FallbackContext sdTtfFallback_;

  // S3c+++: three RESIDENT built-in UI variants (8/10/12pt) built from
  // builtin.ttf with the same PIF1/placeholder secondary chain as PUSH. They
  // are the last-resort tier of the UI string-level fallback chain, so UI Han
  // never shows empty boxes when no SD font (or a Latin-only SD font) is
  // installed. Built once, kept for the process lifetime (UI sizes are fixed).
  std::unique_ptr<TtfEpdFont> builtinUi_[3];
  pushembedfont::FallbackContext builtinUiCtx_[3];
  int builtinUiIds_[3] = {0, 0, 0};
  // Per-size SD UI fallback id currently registered (0 = none). Lets the chain
  // be relinked deterministically after SD font load/unload without reading
  // GfxRenderer's private map. Parallel to kUiFontSizes.
  int sdUiIds_[3] = {0, 0, 0};
  // Build the three resident variants once, then (re)link every UI fallback
  // chain: ubuntu → SD (if any) → builtin variant → end. Idempotent.
  void setupBuiltinUiFallbacks(GfxRenderer& renderer);
  void relinkUiFallbacks(GfxRenderer& renderer);

  // Reader-font faces at other sizes (share ttfSources_).
  struct TtfVariant {
    int fontId;
    uint32_t lastUse;
    std::unique_ptr<TtfEpdFont> font;
  };
  static constexpr size_t MAX_TTF_VARIANTS = TextBlock::MAX_WORD_FONTS + 2;
  std::vector<TtfVariant> ttfVariants_;
  // 000-40b B-3: per-slot fallback ctx for SIZE variants of the SD vector face.
  // Before this only ttf_ itself carried the tier①(builtin)/tier②(PIF1) chain;
  // a 12/16pt variant handed CJK straight to the placeholder — which is what
  // "AI 中文位图偏大、同段字号不齐" looked like on screen. Same lifetime rule
  // as sdTtfFallback_ (system-wide, never freed while handlers are live).
  pushembedfont::FallbackContext sdVariantCtx_[MAX_TTF_VARIANTS];
  bool loadTtfVariant(uint8_t pointSize, int fontId);
  void clearTtfVariants(GfxRenderer& renderer);
#endif  // CROSSPOINT_VECTOR_FONTS
};

// Global SD card font system instance (defined in main.cpp).
extern SdCardFontSystem sdFontSystem;
