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
      return s.face;
    }
  }
  return build(pt, src);
}

TtfEpdFont* CjkFacePool::build(uint8_t pt, const char* src) {
  if (!src) src = "pool";

  auto* f = new (std::nothrow) TtfEpdFont();
  if (!f) {
    LOG_ERR("PFNT", "cjk face alloc failed @%upt", static_cast<unsigned>(pt));
    return nullptr;
  }

  f->addResidentSource(TtfEpdFont::Regular, builtinCjkData(), static_cast<uint32_t>(builtinCjkLen()));
  const bool havePsram = heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM) > 0;
  const size_t cacheBytes = havePsram ? 128 * 1024 : 32 * 1024;
  const uint16_t maxGlyphs = havePsram ? 640 : 256;
  const bool ok = f->load(pt, /*twoBit=*/true, cacheBytes, maxGlyphs);

  if (!ok) {
    delete f;
    return nullptr;
  }
  f->build("\xE5\x95\x8A");  // "啊" — warms the cmap/outline path before the first page
  f->setDiagTag("builtin-cjk");  // 41f: fault attribution label

  // Pick a free slot first, else evict the least recently used face. 41e: the
  // pinned reader size is never a candidate — that eviction was the per-page
  // rebuild behind the repeated Han rasterisation.
  Slot* target = nullptr;
  for (Slot& s : slots_) {
    if (!s.face) {
      target = &s;
      break;
    }
  }
  if (!target) {
    for (Slot& s : slots_) {
      if (pinnedPt_ != 0 && s.pt == pinnedPt_) continue;
      if (!target || s.lastUse < target->lastUse) target = &s;
    }
  }
  if (!target) target = &slots_[0];  // every slot pinned: degrade to LRU
  if (target->face) {
    LOG_INF("PFNT", "cjk evict pt=%u (faces capped at %d)", static_cast<unsigned>(target->pt), kSlots);
    release(*target);
  }
  target->face = f;
  target->pt = pt;
  target->lastUse = ++tick_;
  return f;
}

void CjkFacePool::pin(const uint8_t pt) {
  if (pinnedPt_ == pt) return;
  pinnedPt_ = pt;
  // Warm the pinned size now so the first page turn does not pay for it.
  if (pt != 0) faceFor(pt, "pin");
}

void CjkFacePool::unpin() { pinnedPt_ = 0; }

void CjkFacePool::shutdown() {
  for (Slot& s : slots_) release(s);
}

}  // namespace pushembedfont
