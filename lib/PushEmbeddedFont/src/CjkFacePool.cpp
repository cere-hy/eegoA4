// 41d-6-d3 — see CjkFacePool.h for the rationale.
#include "CjkFacePool.h"

#include <Logging.h>
#include <TtfEpdFont.h>
#include <esp_heap_caps.h>

#include <new>

#include "PushEmbeddedFont.h"

// BUILTIN_CJK_CONTENT_TAG lives in the application header. lib/ -> repo/src.
#include "../../../src/fontIds.h"

namespace pushembedfont {

CjkFacePool& CjkFacePool::instance() {
  static CjkFacePool pool;
  return pool;
}

void CjkFacePool::release(Slot& s) {
  delete s.face;
  s.face = nullptr;
  s.pt = 0;
  s.lastUse = 0;
}

int CjkFacePool::liveFaces() const {
  int n = 0;
  for (const Slot& s : slots_)
    if (s.face) ++n;
  return n;
}

TtfEpdFont* CjkFacePool::faceFor(uint8_t pt, const char* src) {
  if (pt == 0) pt = 12;  // defensive: callers without a size get UI text size
  ++tick_;

  for (Slot& s : slots_) {
    if (s.face && s.pt == pt) {
      s.lastUse = tick_;
      if (reuseLoggedPt_ != pt) {
        reuseLoggedPt_ = pt;
        LOG_INF("PFNT", "cjk init reuse=1 src=pool pt=%u tag=0x%08X faces=%d",
                static_cast<unsigned>(pt), static_cast<unsigned>(BUILTIN_CJK_CONTENT_TAG), liveFaces());
      }
      return s.face;
    }
  }
  return build(pt, src);
}

TtfEpdFont* CjkFacePool::build(uint8_t pt, const char* src) {
  if (!src) src = "pool";
  LOG_INF("PFNT", "cjk init begin src=%s pt=%u tag=0x%08X", src, static_cast<unsigned>(pt),
          static_cast<unsigned>(BUILTIN_CJK_CONTENT_TAG));

  auto* f = new (std::nothrow) TtfEpdFont();
  if (!f) {
    LOG_INF("PFNT", "cjk init done src=%s ret=0 num_glyphs=0 num_charmaps=0 fmt=0x00000000 load=0 pt=%u", src,
            static_cast<unsigned>(pt));
    LOG_ERR("PFNT", "cjk face alloc failed @%upt", static_cast<unsigned>(pt));
    return nullptr;
  }

  f->addResidentSource(TtfEpdFont::Regular, builtinCjkData(), static_cast<uint32_t>(builtinCjkLen()));
  const bool havePsram = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) > 0;
  const size_t cacheBytes = havePsram ? 128 * 1024 : 32 * 1024;
  const uint16_t maxGlyphs = havePsram ? 640 : 256;
  const bool ok = f->load(pt, /*twoBit=*/true, cacheBytes, maxGlyphs);

  const auto d = f->faceDiag();
  LOG_INF("PFNT", "cjk init done src=%s ret=%u num_glyphs=%u num_charmaps=%u fmt=0x%08X load=%d pt=%u", src,
          d.ret, d.numGlyphs, d.numCharmaps, d.formatTag, ok ? 1 : 0, static_cast<unsigned>(pt));

  if (!ok) {
    delete f;
    return nullptr;
  }
  f->build("\xE5\x95\x8A");  // "啊" — warms the cmap/outline path before the first page

  // Pick a free slot first, else evict the least recently used face.
  Slot* target = nullptr;
  for (Slot& s : slots_) {
    if (!s.face) {
      target = &s;
      break;
    }
  }
  if (!target) {
    target = &slots_[0];
    for (Slot& s : slots_)
      if (s.lastUse < target->lastUse) target = &s;
    LOG_INF("PFNT", "cjk evict pt=%u (faces capped at %d)", static_cast<unsigned>(target->pt), kSlots);
    release(*target);
  }
  target->face = f;
  target->pt = pt;
  target->lastUse = ++tick_;
  reuseLoggedPt_ = pt;
  return f;
}

void CjkFacePool::shutdown() {
  for (Slot& s : slots_) release(s);
  reuseLoggedPt_ = 0;
}

}  // namespace pushembedfont
