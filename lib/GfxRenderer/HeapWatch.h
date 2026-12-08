#pragma once
// 41f section 3 — internal-heap sentinel. Warning only: it never retries,
// never evicts a cache and never changes an allocation policy. Its single job
// is to say, on the device, that the face pool / glyph arenas are eating the
// internal heap to the point where the next allocation could fail.
//
// 41e left `Min Free: 5392` behind (41d-M recorded 10108~10784 for the same
// scene). That is a crash risk, not a speed question, so 41g needs to see it
// in the log before a crash shows it instead.

#include <cstddef>

#if defined(ESP_PLATFORM)
#include <Logging.h>
#include <esp_heap_caps.h>
#endif

namespace heapwatch {

constexpr size_t kLowWaterMark = 8192;

inline void warnIfInternalLow(const char* where) {
#if defined(ESP_PLATFORM)
  const size_t freeB = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  if (freeB >= kLowWaterMark) return;
  const size_t minB = heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL);
  LOG_INF("MEM", "[WARN] internal heap low: free=%u min=%u (%s)", static_cast<unsigned>(freeB),
          static_cast<unsigned>(minB), where ? where : "-");
#else
  (void)where;
#endif
}

}  // namespace heapwatch
