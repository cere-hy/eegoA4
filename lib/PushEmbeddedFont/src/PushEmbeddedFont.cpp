#include "PushEmbeddedFont.h"

#include <EpdFontData.h>
#include <Logging.h>
#include <RenderPerf.h>  // 41d-M: PIF1 cover+pack rasterize bucket
#include <TtfEpdFont.h>
#include <esp_heap_caps.h>

#include <MinizConfig.h>  // renamed tinfl API + vendored miniz.h

#include "Pif1Codec.h"
#include "FallbackChain.h"
#include "CjkFacePool.h"
#include "GlyphMirror.h"  // 41e: cross-page glyph cache

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>

namespace pushembedfont {
namespace {

using pushembedfont::Pif1Reader;
using pushembedfont::Pif1View;

// PIF1 decode state: a single shared reader, allocated once. Glyph faults only
// ever run on the single render task (RenderLock serializes build + render), so
// the file-static scratch buffers are safe to reuse and stay OFF the 24KB task
// stack (they were the S3c stack-overflow cause). Tier-③ (SD) is NOT here — it
// lives in each face's FallbackContext so PUSH/FAST cannot clobber each other.
uint8_t* g_blockBuf = nullptr;            // 32 * 77 = 2464 bytes
Pif1View g_view;
Pif1Reader* g_reader = nullptr;
// One-shot CJK-unavailable notice flag, queried by the reader UI. The per-face
// fallback ctx writes through `unavailable`, so PUSH/FAST share this signal.
std::atomic<bool> g_unavailable{false};

// 41d-6-d3: per-page tier histogram. Only the render task calls secondary()
// (RenderLock serialises build + render), so plain counters are enough.
PageTierCounts g_pageTiers{};

// 41d-M: per-page fallback codepoint histogram (see header). Same single-task
// contract as g_pageTiers.
FallbackCpsStats g_fallbackCps{};

// Bucket one codepoint that the primary face could not serve. Called at the
// top of secondary(), so it covers every tier (t1/t2/t3/miss) uniformly: this
// is the set of glyphs the built-in primary is MISSING, which is exactly the
// coverage question the next batch needs to answer.
inline void recordFallbackCp(const uint32_t cp) {
  ++g_fallbackCps.total;
  if (cp >= 0x4E00u && cp <= 0x9FFFu) {
    ++g_fallbackCps.cjk;
  } else if ((cp >= 0x3000u && cp <= 0x303Fu) || (cp >= 0xFF00u && cp <= 0xFFEFu)) {
    ++g_fallbackCps.full;
  } else {
    ++g_fallbackCps.other;
  }
  for (uint32_t i = 0; i < g_fallbackCps.distinct; ++i) {
    if (g_fallbackCps.sample[i] == cp) return;
  }
  if (g_fallbackCps.distinct < 32) g_fallbackCps.sample[g_fallbackCps.distinct++] = cp;
}

// File-static decompressor (~8.3KB) — see S3c P0 stack-overflow fix.
static tinfl_decompressor g_inflateState;

size_t inflateBlock(const uint8_t* src, size_t srcLen, uint8_t* dst, size_t dstCap) {
  tinfl_init(&g_inflateState);
  size_t outLen = dstCap;
  const tinfl_status status = tinfl_decompress(
      &g_inflateState, src, &srcLen, dst, dst, &outLen,
      TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  return status == TINFL_STATUS_DONE ? outLen : 0;
}

inline uint8_t cov2bit(uint8_t a) { return a < 64 ? 0 : a < 128 ? 1 : a < 192 ? 2 : 3; }
inline uint8_t cov1bit(uint8_t a) { return a < 128 ? 0 : 1; }

// Per-codepoint secondary source. `ctx` is the face's FallbackContext.
// Returns true when a glyph was injected into `font`'s face arena for `cp`.
bool secondary(void* ctx, uint32_t cp, uint8_t style, TtfEpdFont& font) {
  FallbackContext* c = static_cast<FallbackContext*>(ctx);

  // 000-40d: lazy chain invalidation. The settings-write path bumps generation
  // via setSdFallback(); drop the confirmed-absent set on first acquisition
  // after a change. No check in the generic draw loop — only here at chain
  // entry, so a font switch re-resolves glyphs that a stale cache had parked.
  if (c) c->refreshIfStale();

  // 41d-M: every codepoint the primary face could not serve lands here, no
  // matter which tier ends up supplying it. Counting at entry (before the
  // absent-set short circuit) keeps the histogram honest for repeated misses.
  recordFallbackCp(cp);

  // 41e: cross-page mirror. The face arena that injectGlyph() writes into is
  // NOT a cache: the CJK pool keeps two faces (reader 16 pt vs status-bar and
  // menu sizes rotate through them) and the SD reader face is reloaded by
  // loadTtfFamily(), whose load() flushes every arena. This mirror is keyed by
  // (pixel size, style, codepoint) and owned here, so a glyph produced once is
  // served by one memcpy on every later page, no matter which face died.
  // Epoch guards a real family/size switch (bumped by SdCardFontSystem).
  const uint8_t glyphPx = static_cast<uint8_t>(font.family().getSizeInPixels() + 0.5f);
  {
    GlyphMirror::Hit hit;
    if (GlyphMirror::instance().lookup(glyphPx, style, cp, hit) && hit.bytes &&
        font.injectGlyph(style, cp, hit.w, hit.h, hit.bitmap, hit.bytes, hit.adv12_4, hit.left, hit.top)) {
      ++g_pageTiers.mirror;
      return true;
    }
  }

  // S3cPF5: confirmed-absent short circuit. A codepoint that already reached
  // tier ④ is known to have NO source; re-running builtin/PIF1/SD rasterising
  // on every occurrence (and every page) was the super-linear built-in cost.
  // Return straight to the placeholder path — no chain, no log.
  if (c && c->isMissing(cp)) {
    // 41d-6-d3: a repeated placeholder still counts on this page, otherwise a
    // page whose every occurrence is a cached miss would report miss=0.
    ++g_pageTiers.miss;
    if (cp >= 0x4E00 && cp <= 0x9FFF) ++g_pageTiers.missU;
    return false;
  }

  // S3c-plus2 tier ①: builtin.ttf VECTOR glyph, for SD-vector faces only.
  // `rasterizedBitmap` uses builtinFace's OWN cmap and does NOT call its
  // secondary_ (TtfEpdFont.cpp:630), so there is no recursion back into this
  // SD face. Copy the packed bitmap into `font`'s arena via injectGlyph.
  if (c && c->builtinFace) {
    uint8_t w = 0, h = 0; uint16_t bytes = 0; int32_t adv = 0; int16_t left = 0, top = 0;
    const uint8_t* bmp = c->builtinFace->rasterizedBitmap(cp, w, h, bytes, adv, left, top, style < 4 ? style : 0);
    if (bmp && bytes && w <= 72 && h <= 72 &&
        font.injectGlyph(style, cp, w, h, bmp, bytes, adv, left, top)) {
      GlyphMirror::instance().store(glyphPx, style, cp, bmp, w, h, bytes, adv, left, top);
      ++c->stats.sdHits;  // builtin-vector tier shares the counter bucket
      ++g_pageTiers.t1;
      return true;
    }
  }

  // 41d-6 tier ①½: embedded CJK vector (builtin-cjk.ttf), FreeType raster at the
  // current reader point size — the SAME TtfEpdFont quantiser (96/128/160) and
  // PSRAM residency as builtin.ttf, so Chinese grey matches Latin. Inserted
  // AFTER tier ① (user's primary vector) and BEFORE tier ② (PIF1 bitmap): a
  // user-chosen SD serif that already has the glyph never reaches secondary(),
  // and a primary face that lacks it gets a smooth vector here before the dot
  // matrix. Bold (style 1) is synthesized inside FtFont via FT_Outline_Embolden
  // (weight=700 on a Regular-only source), so 14pt bold-able → 14pt faux-bold.
  // 41d-6-d3: the face is resolved from the process-wide pool by point size.
  // Every chain (builtin UI, dictionary, definition card) reaches it without
  // per-path wiring; cjkPt==0 keeps the tier off for host tests.
  TtfEpdFont* cjk = (c != nullptr && c->cjkPt != 0) ? CjkFacePool::instance().faceFor(c->cjkPt, "pool") : nullptr;
  if (cjk) {
    uint8_t w = 0, h = 0; uint16_t bytes = 0; int32_t adv = 0; int16_t left = 0, top = 0;
    const uint8_t* bmp = cjk->rasterizedBitmap(cp, w, h, bytes, adv, left, top, style < 4 ? style : 0);
    if (bmp && bytes && w <= 72 && h <= 72 &&
        font.injectGlyph(style, cp, w, h, bmp, bytes, adv, left, top)) {
      GlyphMirror::instance().store(glyphPx, style, cp, bmp, w, h, bytes, adv, left, top);
      ++c->stats.pif1Hits;  // embedded-CJK bucket (reuses an existing counter)
      ++g_pageTiers.t2;
      return true;
    }
  }

  // Tier ②: PIF1 Han bitmap.
  if (g_reader) {
    uint8_t rec[kPif1Record];
    if (g_reader->get(cp, rec)) {
      // S3c P1: getSizeInPixels() is an em ppem; PIF1 px is asc-desc height.
      // pif1PxFromEmPx() converts em->asc-desc (x1.448) before the scaling formulas.
      const int px = pif1PxFromEmPx(font.family().getSizeInPixels());
      const int w = scaledW(rec[2], px);
      const int h = scaledW(rec[3], px);
      if (w > 0 && h > 0 && w <= 72 && h <= 72) {
        // 41d-M: PIF1 cover expansion + 2bpp pack is the rasterize half of this
        // tier; time it so the bucket is comparable with the FreeType path.
        const uint32_t perfT0 = renderperf::nowUs();
        static uint8_t cover[72 * 72];
        for (int y = 0; y < h; ++y)
          for (int x = 0; x < w; ++x) cover[y * w + x] = coverage(rec, w, h, x, y);
        const bool twoBit = true;
        static uint8_t packed[72 * 72 / 4 + 4];
        size_t n = 0;
        if (twoBit) {
          std::memset(packed, 0, sizeof(packed));
          for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) {
              const uint8_t v = cov2bit(cover[y * w + x]);
              packed[(y * w + x) >> 2] |= v << ((3 - ((y * w + x) & 3)) * 2);
            }
          n = (size_t(w) * h + 3) / 4;
        } else {
          for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x) packed[n++] = cov1bit(cover[y * w + x]) ? 0xFF : 0x00;
        }
        renderperf::addRasterize(renderperf::nowUs() - perfT0);
        const int adv = scaledAdvance(rec[4], px);
        const int left = scaledLeft(s8(rec[0]), px);
        const int top = -scaledTop(s8(rec[1]), px);
        const int32_t adv12 = adv << 4;
        if (font.injectGlyph(style, cp, uint8_t(w), uint8_t(h), packed, uint16_t(n), adv12,
                             int16_t(left), int16_t(top))) {
          GlyphMirror::instance().store(glyphPx, style, cp, packed, uint8_t(w), uint8_t(h), uint16_t(n), adv12,
                                        int16_t(left), int16_t(top));
          if (c) ++c->stats.pif1Hits;
          ++g_pageTiers.t3;
          return true;
        }
      }
    }
  }

  // Tier ③: SD full font (LXGW) for GB2312-outside codepoints. Per-face pointer.
  // Shared self-reference guard: an SD-vector face must never call itself here
  // (would recurse); PUSH/FAST point at ttf_ (a different face) and are allowed.
  if (c && fallbackchain::sdFontAllowed(c->sdFont != nullptr, c->sdFont == &font)) {
    uint8_t w = 0, h = 0; uint16_t bytes = 0; int32_t adv = 0; int16_t left = 0, top = 0;
    const uint8_t* bmp = c->sdFont->rasterizedBitmap(cp, w, h, bytes, adv, left, top, style < 4 ? style : 0);
    if (bmp && bytes && w <= 72 && h <= 72 && font.injectGlyph(style, cp, w, h, bmp, bytes, adv, left, top)) {
      ++c->stats.sdHits;
      return true;
    }
  }

  // Tier ④: no source has this codepoint. Graceful degradation: leave it to
  // EpdFont's replacement glyph (transparent box) + ONE ASCII log line per
  // codepoint. Never fail the page. Record the absence so later occurrences
  // short-circuit at the top of this function (no chain, no log). Track CJK
  // miss ratio so a wildly unsupported doc can show the ASCII notice once.
  if (c) ++c->stats.misses;
  ++g_pageTiers.miss;
  if (cp >= 0x4E00 && cp <= 0x9FFF) ++g_pageTiers.missU;
  const bool newMiss = c ? c->markMissing(cp) : true;
  if (newMiss) {
    LOG_INF("PFNT", "glyph miss U+%04X (tiers 1-3 all failed; placeholder)", (unsigned)cp);
  }
  if (cp >= 0x3400 && cp <= 0x9FFF) {
    if (c) {
      ++c->cjkSeen;
      ++c->cjkMissing;
      if (c->unavailable && c->cjkSeen >= 20 && c->cjkMissing * 5 > c->cjkSeen)
        static_cast<std::atomic<bool>*>(c->unavailable)->store(true, std::memory_order_release);
    }
  }
  return false;
}

// Advance-only query. Mirrors secondary()'s tier order but touches NO bitmap.
bool advanceOnly(void* ctx, uint32_t cp, uint8_t style, TtfEpdFont& font, uint16_t& adv12_4) {
  FallbackContext* c = static_cast<FallbackContext*>(ctx);
  // 000-40d: measure path must observe the same generation as the draw path,
  // else a stale absent set could hand back a cached advance after a font
  // switch. Same lazy one-time drop, no generic draw-loop check.
  if (c) c->refreshIfStale();
  // S3cPF5: measure path must honour the same confirmed-absent set as the draw
  // path, otherwise every measure pass re-runs builtin/PIF1/SD advance lookups
  // for a glyph the draw pass already proved absent. Note: a glyph can have an
  // advance in f.advances (cached) even when absent from the bitmap tier; that
  // cache is checked by getAdvance() before this handler and stays authoritative.
  if (c && c->isMissing(cp)) return false;
  // S3c-plus2 tier ①: builtin.ttf VECTOR advance, SD-vector faces only.
  // primaryAdvanceOnly() touches only builtinFace's cmap/table — NEVER its
  // advanceHandler_ — so it cannot recurse back into this SD face's chain.
  // It also never rasterizes, preserving advance-only (zero-rasterize measure).
  if (c && c->builtinFace && c->builtinFace->primaryAdvanceOnly(cp, style < 4 ? style : 0, adv12_4)) return true;
  // 41d-6 tier ①½: embedded CJK vector advance — measure-only, same face and
  // point size as the draw path, so line breaking uses the vector advance (no
  // rasterize). Must stay in lock-step with secondary(): same tier position.
  TtfEpdFont* cjk = (c != nullptr && c->cjkPt != 0) ? CjkFacePool::instance().faceFor(c->cjkPt, "pool") : nullptr;
  if (cjk && cjk->primaryAdvanceOnly(cp, style < 4 ? style : 0, adv12_4)) return true;
  // Tier ②: PIF1 Han bitmap — advance straight from record[4].
  if (g_reader) {
    const int px = pif1PxFromEmPx(font.family().getSizeInPixels());
    if (pif1AdvanceOnly(*g_reader, cp, px, adv12_4)) return true;
  }
  // Tier ③: SD full font (LXGW) — per-face pointer, its own advance path.
  // Same self-reference guard as secondary(): no recursion for SD-vector faces.
  if (c && fallbackchain::sdFontAllowed(c->sdFont != nullptr, c->sdFont == &font) &&
      c->sdFont->getAdvance(cp, style < 4 ? style : 0, adv12_4)) return true;
  // Tier ④: no source has an advance for this codepoint.
  return false;
}

}  // namespace

// S3c+ global bitmap-font fallback thunks. ctx is a STABLE holder whose `face`
// is updated whenever the embedded PUSH/FAST face is (re)built on point-size
// change — so global font objects wire their handlers exactly once at startup.
struct EmbeddedFaceHolder {
  TtfEpdFont* face = nullptr;
};
static EmbeddedFaceHolder g_embeddedHolder{};

static const EpdGlyph* globalGlyphMiss(void* ctx, uint32_t cp) {
  TtfEpdFont* embedded = static_cast<EmbeddedFaceHolder*>(ctx)->face;
  return embedded ? embedded->glyphForGlobal(cp) : nullptr;
}
static const uint8_t* globalBitmap(void* ctx, const EpdGlyph* glyph) {
  TtfEpdFont* embedded = static_cast<EmbeddedFaceHolder*>(ctx)->face;
  return embedded ? embedded->bitmapForGlobal(glyph) : nullptr;
}

void setEmbeddedFace(TtfEpdFont* face) { g_embeddedHolder.face = face; }

void installGlobalFallback(EpdFontData& data) {
  // Only wire the miss path; leave all baked metrics/kerning tables untouched.
  // glyphMissCtx is the stable holder, not the face itself, so face rebuilds
  // need no re-wiring of global font objects.
  data.glyphMissHandler = &globalGlyphMiss;
  data.glyphMissCtx = &g_embeddedHolder;
  data.vectorBitmapHandler = &globalBitmap;
  data.coverageHandler = nullptr;  // global Noto Sans intervals are complete;
                                   // no RAM-only coverage index to consult.
}

void setSdFallback(FallbackContext& ctx, TtfEpdFont* font) {
  // 000-40d: settings-write signal. ensurePushFont() calls this on EVERY
  // reader entry AND on family/size changes; bump generation unconditionally
  // so the draw path lazily re-resolves absent glyphs after a font switch —
  // even when the SD pointer is unchanged (same family, size-only rebuild).
  // The pointer check below stays for the immediate tier-③ reset.
  ctx.invalidate();
  // S3cPF5: the tier-③ source changed (font loaded/removed). Glyphs previously
  // confirmed absent may now be supplied by the new SD font — invalidate.
  if (ctx.sdFont != font) ctx.resetMissing();
  ctx.sdFont = font;
}

void installSdVectorFallback(TtfEpdFont& font, FallbackContext& ctx, TtfEpdFont& builtinFace) {
  // Tier ① builtin vector; tier ② PIF1; tier ③ intentionally DISABLED (the
  // face itself is the user's SD choice — self-reference is a no-op and any
  // callback would recurse). Do NOT inherit pushFallback_.sdFont here.
  ctx.builtinFace = &builtinFace;
  ctx.sdFont = nullptr;
  ctx.stats = Stats{};
  ctx.cjkSeen = ctx.cjkMissing = 0;
  ctx.resetMissing();  // S3cPF5: fresh face — rebuild the absent set from scratch
  ctx.unavailable = &g_unavailable;
  font.setSecondaryHandler(&secondary, &ctx);
  font.setAdvanceHandler(&advanceOnly, &ctx);
}

void installInto(TtfEpdFont& pushFont, FallbackContext& ctx, uint8_t cjkPt, const char* cjkSrc) {
  if (!g_reader) {
    const size_t viewSize = uihanzi_bin_end - uihanzi_bin_start;
    g_view = Pif1View{uihanzi_bin_start, viewSize};
    g_blockBuf = static_cast<uint8_t*>(heap_caps_malloc(kPif1Block * kPif1Record, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_blockBuf) {
      g_blockBuf = static_cast<uint8_t*>(malloc(kPif1Block * kPif1Record));
    }
    if (g_blockBuf && g_view.valid()) {
      g_reader = new (std::nothrow) Pif1Reader(g_view, g_blockBuf, inflateBlock);
    }
    if (!g_reader) LOG_ERR("PFNT", "PIF1 init failed: bin=%d buf=%d", g_view.valid() ? 1 : 0, g_blockBuf ? 1 : 0);
  }
  ctx.builtinFace = nullptr;  // PUSH/FAST are themselves the builtin primary — never tier① into self
  ctx.stats = Stats{};
  ctx.cjkSeen = ctx.cjkMissing = 0;
  ctx.resetMissing();  // S3cPF5: point-size rebuild — re-confirm absences
  // 41d-6-final: record the size this chain wants, then warm the matching face
  // through the pool at install time (before the first page) instead of on a
  // mid-render miss. Passing 0 keeps the tier off.
  ctx.cjkPt = cjkPt;
  if (cjkPt != 0) CjkFacePool::instance().faceFor(cjkPt, cjkSrc ? cjkSrc : "push");
  ctx.unavailable = &g_unavailable;
  g_unavailable.store(false, std::memory_order_release);
  pushFont.setSecondaryHandler(&secondary, &ctx);
  pushFont.setAdvanceHandler(&advanceOnly, &ctx);
  LOG_INF("PFNT", "installed: pif1=%d sd=%d binChars=%u advOnly=1", g_reader ? 1 : 0, ctx.sdFont ? 1 : 0,
          g_view.valid() ? g_view.count() : 0u);
}

// Global bitmap-font fallback is installed by SdCardFontSystem using the public
// bridge methods on TtfEpdFont (glyphForGlobal / bitmapThunk) — no copies of the
// embedded glyph cross module boundaries here. See TtfEpdFont::installGlobalFallback.

bool takePushFontUnavailable() { return g_unavailable.exchange(false, std::memory_order_acq_rel); }

Stats stats() {
  // Diagnostics reflect the last installed face's ctx; SdCardFontSystem owns
  // it, so expose a neutral snapshot here (host tests use the algorithm header).
  return Stats{};
}

// 41d-6-d3: page histogram plumbing. The reader resets at page start, snapshots
// after the B/W pass (the gray pass re-rasterises and would double-count), and
// prints the snapshot next to its "Page render" timing line.
void resetPageTiers() {
  g_pageTiers = PageTierCounts{};
  g_fallbackCps = FallbackCpsStats{};
}
PageTierCounts pageTiers() { return g_pageTiers; }

void resetFallbackCps() { g_fallbackCps = FallbackCpsStats{}; }
FallbackCpsStats fallbackCps() { return g_fallbackCps; }

}  // namespace pushembedfont
