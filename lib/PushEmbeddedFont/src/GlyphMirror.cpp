#include "GlyphMirror.h"

#include <Logging.h>
#include <esp_heap_caps.h>

#include <cstring>
#include <new>

namespace pushembedfont {
namespace {
constexpr uint32_t kProbe = 8;  // linear probe depth before giving up
}

GlyphMirror& GlyphMirror::instance() {
  static GlyphMirror mirror;
  return mirror;
}

uint32_t GlyphMirror::hashOf(const uint8_t sizePx, const uint8_t style, const uint32_t cp) {
  uint32_t h = cp * 2654435761u;
  h ^= (static_cast<uint32_t>(sizePx) << 8) | style;
  h *= 2246822519u;
  return h;
}

bool GlyphMirror::ensureAllocated() const {
  if (slots_) return true;
  // Lazy: a reader that never misses a glyph never pays for the mirror.
  auto* e = static_cast<Entry*>(heap_caps_malloc(sizeof(Entry) * kSlots, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!e) e = static_cast<Entry*>(malloc(sizeof(Entry) * kSlots));
  if (!e) {
    LOG_ERR("PFNT", "glyph mirror: entry table alloc failed (%u B)", (unsigned)(sizeof(Entry) * kSlots));
    return false;
  }
  auto* s = static_cast<uint8_t*>(heap_caps_malloc(kSlots * kSlotBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!s) s = static_cast<uint8_t*>(malloc(kSlots * kSlotBytes));
  if (!s) {
    free(e);
    LOG_ERR("PFNT", "glyph mirror: bitmap pool alloc failed (%u B)", (unsigned)(kSlots * kSlotBytes));
    return false;
  }
  std::memset(e, 0, sizeof(Entry) * kSlots);
  entries_ = e;
  slots_ = s;
  LOG_INF("PFNT", "glyph mirror ready: %d slots x %u B (%u KB)", kSlots, (unsigned)kSlotBytes,
          (unsigned)((sizeof(Entry) * kSlots + kSlots * kSlotBytes) / 1024));
  return true;
}

bool GlyphMirror::lookup(const uint8_t sizePx, const uint8_t style, const uint32_t cp, Hit& out) const {
  ++stats_.lookup;
  lastSizePx_ = sizePx;
  if (!slots_) return false;
  const uint32_t base = hashOf(sizePx, style, cp) % kSlots;
  for (uint32_t i = 0; i < kProbe; ++i) {
    const Entry& e = entries_[(base + i) % kSlots];
    if (e.stamp == 0) return false;  // empty slot terminates the probe chain
    if (e.epoch != epoch_) continue;  // produced by a different primary face
    if (e.cp == cp && e.sizePx == sizePx && e.style == style) {
      out.bitmap = slots_ + static_cast<size_t>((base + i) % kSlots) * kSlotBytes;
      out.w = e.w;
      out.h = e.h;
      out.bytes = e.bytes;
      out.adv12_4 = e.adv12_4;
      out.left = e.left;
      out.top = e.top;
      ++stats_.hit;
      return true;
    }
  }
  return false;
}

bool GlyphMirror::store(const uint8_t sizePx, const uint8_t style, const uint32_t cp, const uint8_t* bmp2bit,
                        const uint8_t w, const uint8_t h, const uint16_t bytes, const int32_t adv12_4,
                        const int16_t left, const int16_t top) {
  // 41f: every store attempt is counted, including the ones rejected below —
  // the reject split is how 41g decides between "table too small" and "glyph
  // too large / probe too shallow".
  ++stats_.store;
  lastSizePx_ = sizePx;
  if (!bmp2bit || bytes == 0 || bytes > kSlotBytes) {
    if (bytes > kSlotBytes) ++stats_.rejectBig;
    return false;
  }
  if (!ensureAllocated()) return false;

  const uint32_t base = hashOf(sizePx, style, cp) % kSlots;
  uint32_t slot = kSlots;
  uint32_t stale = kSlots;  // first entry left over from an older primary face
  for (uint32_t i = 0; i < kProbe; ++i) {
    const uint32_t idx = (base + i) % kSlots;
    const Entry& e = entries_[idx];
    if (e.stamp == 0) {
      slot = idx;
      break;
    }
    if (e.epoch == epoch_ && e.cp == cp && e.sizePx == sizePx && e.style == style) {
      slot = idx;  // refresh in place
      break;
    }
    if (e.epoch != epoch_ && stale == kSlots) stale = idx;
  }
  if (slot == kSlots) slot = stale;   // reuse a dead-epoch slot
  if (slot == kSlots) {
    ++stats_.rejectFull;  // probe window full: not mirrored, no loss
    return false;
  }

  Entry& e = entries_[slot];
  if (e.stamp == 0) ++used_;
  e.cp = cp;
  e.sizePx = sizePx;
  e.style = style;
  e.epoch = epoch_;
  e.w = w;
  e.h = h;
  e.bytes = bytes;
  e.adv12_4 = adv12_4;
  e.left = left;
  e.top = top;
  e.stamp = ++tick_;
  std::memcpy(slots_ + static_cast<size_t>(slot) * kSlotBytes, bmp2bit, bytes);
  return true;
}

void GlyphMirror::reset() {
  if (!entries_) return;
  std::memset(entries_, 0, sizeof(Entry) * kSlots);
  used_ = 0;
  tick_ = 0;
}

void GlyphMirror::bumpEpoch() {
  // O(1): entries stay in place but carry the previous epoch, so lookup skips
  // them and store reclaims the slots first. No memset, no pause on a font
  // switch inside the reader.
  ++epoch_;
  used_ = 0;
  tick_ = 0;
}

void GlyphMirror::shutdown() {
  if (entries_) {
    free(entries_);
    entries_ = nullptr;
  }
  if (slots_) {
    free(slots_);
    slots_ = nullptr;
  }
  used_ = 0;
  tick_ = 0;
}

}  // namespace pushembedfont
