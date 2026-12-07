#pragma once

// 41c-R1 — adaptive draft/refine scheduling policy (pure logic, no I/O).
//
// The reader paints a page turn with a short "draft" waveform (W18 by default,
// W24 as fallback) and, if the reader then goes idle for refineDelay(), washes
// the residual with one full-length W37 refresh. The policy owns only the
// timing/telemetry; the caller issues the actual refreshes (blocking, on the
// existing display() path — R1 has no segmented executor).
//
// Rules (all unit-tested):
//   * a page turn arms a refine; refine fires once idle >= refineDelay()
//   * a refine interrupted by the next page turn counts as an abort; two
//     consecutive aborts push the delay 300 -> 600 ms
//   * five consecutive clean refines pull it back to 300 ms
//   * ten consecutive pure-draft turns force a refine regardless of idle time
//   * a completed refine resets the draft streak and (caller-side) the periodic
//     full-refresh counter, so a refine and a full refresh never double up
//
// Scene isolation: constructing/using this policy is the reader's alone. Menu,
// lookup, settings and the remote UI never touch it, so their refresh sequence
// is byte-identical to baseline by construction.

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

  // A reader page turn is about to be painted with the draft waveform.
  void onPageTurn(uint32_t nowMs) {
    if (!active_) return;
    ++draftStreak_;
    if (draftStreak_ >= kDraftsForForce) forceRefine_ = true;
    pendingRefine_ = true;
    lastPageTurnMs_ = nowMs;
  }

  // True when the caller should issue a W37 refine now.
  bool shouldRefine(uint32_t nowMs) const {
    if (!active_ || refining_ || !pendingRefine_) return false;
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

  // Caller finished the blocking refine. `interrupted` is true when a page turn
  // arrived while the refine held BUSY (the reader inspects the queued key).
  // Interrupts drive the backoff; clean refines drive the recovery.
  void endRefine(bool interrupted) {
    refining_ = false;
    draftStreak_ = 0;
    if (interrupted) {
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
  uint32_t lastPageTurnMs_ = 0;
  uint32_t refineDelayMs_ = kBaseDelayMs;
  uint8_t abortStreak_ = 0;
  uint8_t cleanStreak_ = 0;
  uint8_t draftStreak_ = 0;
};

}  // namespace reader
