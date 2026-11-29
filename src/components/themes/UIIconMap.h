#pragma once

// 000-40a A-2: single source of truth for UIIcon -> bitmap.
// Lyra's text menu and the cover-grid tab bar both resolve icons through here,
// so the same function can never show two different bitmaps in the two themes.
// The implementation lives in UIIconMap.cpp (one TU) so the icon bitmaps are
// emitted exactly once; making it inline would duplicate every 32x32 array in
// each translation unit that includes this header.

#include <cstdint>

#include "components/themes/BaseTheme.h"

// Moved verbatim from LyraTheme.cpp's anonymous namespace (function body
// unchanged).
const uint8_t* iconForName(UIIcon icon);

// 000-40a A-2: cover-grid tab slot -> semantic icon.
// The grid bar has 4 tabs when no OPDS/Plugins slot is active
// (Folder / Library / Settings / Push) and 5 when it is, with the slot entry
// at drawing index 2. Slots below are keyed by the 0-based DRAWING index
// (post-skip), which is exactly what the old hand-rolled slot shift was
// emulating — replacing the shift with this table removes the drift.
inline UIIcon gridTabIcon(int index, bool hasSlot, bool opdsSlot) {
  static constexpr UIIcon kNoSlot[4] = {Folder, Library, Settings, Push};
  static constexpr UIIcon kWithSlot[5] = {Folder, Library, Plugins, Settings, Push};
  if (!hasSlot) {
    return (index >= 0 && index < 4) ? kNoSlot[index] : None;
  }
  if (index == 2 && opdsSlot) {
    return Book;
  }
  return (index >= 0 && index < 5) ? kWithSlot[index] : None;
}
