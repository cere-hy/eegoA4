#pragma once

// 41c-R2 — adaptive draft/refine scheduling policy (pure logic, no I/O).
//
// The reader paints a page turn with a short "draft" waveform (half the stock
// Gray3 frames by default, two thirds as the fallback) and, if the reader then
// goes idle for refineDelay(), may wash the residual with one full-length W37F
// refresh. The policy owns only the timing/telemetry; the caller issues the
// actual refreshes.
//
// SEMANTICS OF A "COLLISION" (read me before tuning):
//   The refine is a BLOCKING full-frame refresh (0x12 -> waitBusy). The main
//   loop cannot run while it is in flight, so nothing can pre-empt it. What
//   `keyHeldAtEnd` reports is therefore NOT "the refine was interrupted"; it is
//   "a page key was still held when the blocking refresh returned, so that
//   press queued behind it". The backoff does not protect the refine — it
//   reduces how often a wash lands on a reader who is actively turning pages.
//
// Rules (all unit-tested):
//   * refine is OFF unless setRefineEnabled(true): W37F belongs to the stock
//     FULL GC family and flashes every pixel through black (41c-R2 receipt §2)
//   * a page turn arms a refine; refine fires once idle >= refineDelay()
//   * two consecutive key-held refines push the delay 300 -> 600 ms
//   * five consecutive clean refines pull it back to 300 ms
//   * ten consecutive pure-draft turns force a refine regardless of idle time
//   * onExit resets all state
//
// Scene isolation: constructing/using this policy is the reader's alone. Menu,
// lookup, settings and the remote UI never touch it, and the draft one-shot is
// only set from the reader, so their refresh sequence is byte-identical.

#include <cstdint>

namespace reader {

class AdaptiveRefreshPolicy {
 public:
  static constexpr uint32_t kBaseDelayMs = 300;
  static constexpr uint32_t kBackoffDelayMs = 600;
  static constexpr uint8_t kAbortsForBackoff = 2;
  static constexpr uint8_t kCleanForRecover = 5;
  static constexpr uint8_t kDraftsForForce = 10;

  void onEnter() {
    active_ = true;
    reset();
  }

  void onExit() {
    active_ = false;
    reset();
  }

  // Off by default: the refine bank flashes black. Persisted in NVS
  // cp_wave/refine and re-applied every loop by ReaderActivity.
  void setRefineEnabled(bool on) {
    if (!on) {
      pendingRefine_ = false;
      forceRefine_ = false;
      draftStreak_ = 0;
    }
    refineEnabled_ = on;
  }
  bool refineEnabled() const { return refineEnabled_; }

  // A reader page turn was just painted (armed from markPageRendered, i.e. on
  // the path that actually commits the page, not on the FAST-only helper).
  void onPageTurn(uint32_t nowMs) {
    if (!active_ || !refineEnabled_) return;
    ++draftStreak_;
    if (draftStreak_ >= kDraftsForForce) forceRefine_ = true;
    pendingRefine_ = true;
    lastPageTurnMs_ = nowMs;
  }

  // True when the caller should issue a W37F refine now.
  bool shouldRefine(uint32_t nowMs) const {
    if (!refineEnabled_ || !active_ || refining_ || !pendingRefine_) return false;
    if (forceRefine_) return true;
    return (nowMs - lastPageTurnMs_) >= refineDelayMs_;
  }

  // Caller begins the blocking refine.
  void beginRefine(uint32_t nowMs) {
    (void)nowMs;
    refining_ = true;
    pendingRefine_ = false;
    forceRefine_ = false;
  }

  // Caller finished the blocking refine. `keyHeldAtEnd` is true when a page key
  // was still held after waitBusy returned; the queued press is handled on the
  // next loop and is never lost. This is a collision counter, not pre-emption.
  void endRefine(bool keyHeldAtEnd) {
    refining_ = false;
    draftStreak_ = 0;
    if (keyHeldAtEnd) {
      ++abortStreak_;
      cleanStreak_ = 0;
      if (abortStreak_ >= kAbortsForBackoff) refineDelayMs_ = kBackoffDelayMs;
    } else {
      ++cleanStreak_;
      abortStreak_ = 0;
      if (cleanStreak_ >= kCleanForRecover) refineDelayMs_ = kBaseDelayMs;
    }
  }

  bool isActive() const { return active_; }
  bool isRefining() const { return refining_; }
  uint32_t refineDelayMs() const { return refineDelayMs_; }
  uint8_t abortStreak() const { return abortStreak_; }
  uint8_t cleanStreak() const { return cleanStreak_; }
  uint8_t draftStreak() const { return draftStreak_; }

 private:
  void reset() {
    lastPageTurnMs_ = 0;
    refineDelayMs_ = kBaseDelayMs;
    abortStreak_ = 0;
    cleanStreak_ = 0;
    draftStreak_ = 0;
    pendingRefine_ = false;
    forceRefine_ = false;
    refining_ = false;
  }

  bool active_ = false;
  bool refining_ = false;
  bool pendingRefine_ = false;
  bool forceRefine_ = false;
  bool refineEnabled_ = false;  // OFF until the caller enables it
  uint32_t lastPageTurnMs_ = 0;
  uint32_t refineDelayMs_ = kBaseDelayMs;
  uint8_t abortStreak_ = 0;
  uint8_t cleanStreak_ = 0;
  uint8_t draftStreak_ = 0;
};

}  // namespace reader
