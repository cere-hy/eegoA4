// 41c-R1 waveform diff assertions.
//
// Compiles the REAL Uc8279cA4Luts.h (constexpr tables included) against a tiny
// Arduino.h stub and checks that W18/W24 differ from the FAST (W37) table in
// exactly one respect: the 6-bit frame count. Every byte's 2-bit drive level
// (b & 0xc0) must be identical, so the VSH/VSL electrical encoding is carried
// over untouched. Any other difference fails the build's test run.
//
// Build/run:  python3 test/waveform/run_waveform.py
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "Uc8279cA4Luts.h"

using namespace freeink;

static int g_fail = 0;
static int g_checks = 0;

static void fail(const char* what, int rec, int byte, int got, int want) {
  std::printf("FAIL %-6s rec=0x%02X byte=%02d got=0x%02X want=0x%02X\n", what, 0x20 + rec, byte, got, want);
  ++g_fail;
}

// Expected scaled frame count for a byte, matching scaleFastFrames().
static int wantFrames(int b, int num, int den) {
  if ((b & 0x3f) == 0) return 0;
  int f = ((b & 0x3f) * num + den / 2) / den;
  if (f < 1) f = 1;
  if (f > 0x3f) f = 0x3f;
  return f;
}

static void checkBank(const char* name, const uint8_t* const bank[5], const uint8_t* const base[5], int num,
                      int den) {
  for (int r = 0; r < 5; ++r) {
    for (int i = 0; i < A4_UC8279C_LUT_LENGTH; ++i) {
      ++g_checks;
      // 1. length is the frozen 49 bytes (implicit — loop bound above).
      // 2. drive level (high 2 bits) is byte-identical to the FAST bank.
      if ((bank[r][i] & 0xc0) != (base[r][i] & 0xc0)) fail(name, r, i, bank[r][i], base[r][i]);
      // 3. every other bit pattern: only the low 6 bits on group bytes 1..4 may move.
      const int off = i % 7;
      const bool scalable = (off >= 1 && off <= 4);
      if (!scalable && bank[r][i] != base[r][i]) {
        fail(name, r, i, bank[r][i], base[r][i]);  // header/level bytes must not move at all
      }
      if (scalable) {
        const int want = wantFrames(base[r][i], num, den);
        if ((bank[r][i] & 0x3f) != want) fail(name, r, i, bank[r][i] & 0x3f, want);
      }
    }
  }
  // 4. all three banks are 49 bytes (compile-time size check).
  static_assert(sizeof(A4_UC8279C_W18_LUT_20) == A4_UC8279C_LUT_LENGTH, "W18 record length");
}

// 41c-R2: the page turn commits through the Gray3 transition table, not FAST.
// Drafting it must move ONLY the frame fields (after the per-page patches) and
// keep every level bit. Stock Gray3 total is 36 frames on the longest record, so
// x1/2 must land <=18 and x2/3 <=24.
static int recordTotal(const uint8_t* rec, int len) {
  int total = 0;
  for (int g = 0; g + 7 <= len; g += 7)
    for (int k = 1; k <= 4; ++k) total += rec[g + k] & 0x3f;
  return total;
}

static void checkGray3Draft() {
  for (int r = 0; r < 5; ++r) {
    for (int patched = 0; patched <= 1; ++patched) {
      for (int ratio = 0; ratio < 2; ++ratio) {
        const uint32_t num = ratio == 0 ? 1 : 2;
        const uint32_t den = ratio == 0 ? 2 : 3;
        uint8_t base[A4_UC8279C_LUT_LENGTH] = {};
        std::memcpy(base, A4_UC8279C_GRAY3_TRANSITION_LUT[r], A4_UC8279C_GRAY3_RECORD_LENGTH);
        if (patched) {
          if (r == 4) base[2] = A4_UC8279C_GRAY3_NO_WHITE_CLEAR;
          if (r == 2) base[1] = A4_UC8279C_GRAY3_NO_BLACK_DRIVE;
          if (r == 3) base[2] = A4_UC8279C_GRAY3_NO_BLACK_GRAY;
        }
        uint8_t got[A4_UC8279C_LUT_LENGTH];
        std::memcpy(got, base, sizeof(got));
        const int baseTotal = recordTotal(base, A4_UC8279C_GRAY3_RECORD_LENGTH);
        scaleGray3Frames(got, num, den);
        for (int i = 0; i < A4_UC8279C_GRAY3_RECORD_LENGTH; ++i) {
          ++g_checks;
          const int off = i % 7;
          const bool frameSlot = off >= 1 && off <= 4;
          if ((got[i] & 0xc0) != (base[i] & 0xc0)) fail(ratio ? "G3x2/3" : "G3x1/2", r, i, got[i], base[i]);
          if (!frameSlot && got[i] != base[i]) fail("G3hdr", r, i, got[i], base[i]);
          if (frameSlot) {
            const int want = wantFrames(base[i], num, den);
            if ((got[i] & 0x3f) != want) fail("G3frm", r, i, got[i] & 0x3f, want);
          }
        }
        const int total = recordTotal(got, A4_UC8279C_GRAY3_RECORD_LENGTH);
        ++g_checks;
        // 0x21 is the HOLD record (all-zero frames); scaling it must stay 0.
        // Otherwise per-field rounding-to-nearest may add a frame or two overall.
        const int ceiling = static_cast<int>(static_cast<long>(baseTotal) * num / den) + 2;
        if ((baseTotal == 0 && total != 0) || (baseTotal > 0 && (total < 1 || total > ceiling))) {
          std::printf("FAIL G3 total %d base=%d r=%d patched=%d ratio=%d\n", total, baseTotal, r, patched, ratio);
          ++g_fail;
        }
      }
    }
  }
}

// 41c-R2: settle the 6-bit frame encoding. The SDK's half-frame transform
// (b&0xc0)|((b&0x3f)+1)>>1 is round-half-up, not a stored "frames-1" undo: the
// stock FULL bank sums to exactly 62 frames on every record, which is the
// measured ~780 ms at the 12.6 ms/frame anchor. A stored (frames-1) field would
// sum to 57 there and could not produce that timing. FAST 0x21..0x24 = 36.
static void checkFrameEncoding() {
  const uint8_t* const full[5] = {A4_UC8279C_LUT_20, A4_UC8279C_LUT_21, A4_UC8279C_LUT_22,
                                  A4_UC8279C_LUT_23, A4_UC8279C_LUT_24};
  for (int r = 0; r < 5; ++r) {
    ++g_checks;
    const int total = recordTotal(full[r], A4_UC8279C_LUT_LENGTH);
    if (total != 62) {
      std::printf("FAIL FULL rec 0x%02X total %d != 62\n", 0x20 + r, total);
      ++g_fail;
    }
  }
  const uint8_t* const fast[5] = {A4_UC8279C_FAST_LUT_20, A4_UC8279C_FAST_LUT_21, A4_UC8279C_FAST_LUT_22,
                                  A4_UC8279C_FAST_LUT_23, A4_UC8279C_FAST_LUT_24};
  for (int r = 1; r < 5; ++r) {
    ++g_checks;
    if (recordTotal(fast[r], A4_UC8279C_LUT_LENGTH) != 36) {
      std::printf("FAIL FAST rec 0x%02X total %d != 36\n", 0x20 + r,
                  recordTotal(fast[r], A4_UC8279C_LUT_LENGTH));
      ++g_fail;
    }
  }
  ++g_checks;
  if (recordTotal(A4_UC8279C_FAST_LUT_20, A4_UC8279C_LUT_LENGTH) != 50) {
    std::printf("FAIL FAST 0x20 total != 50\n");
    ++g_fail;
  }
  for (int r = 1; r < 5; ++r) {
    ++g_checks;
    if (recordTotal(A4_UC8279C_WAVE_W18[r], A4_UC8279C_LUT_LENGTH) != 18) {
      std::printf("FAIL W18 rec 0x%02X total != 18\n", 0x20 + r);
      ++g_fail;
    }
    ++g_checks;
    if (recordTotal(A4_UC8279C_WAVE_W24[r], A4_UC8279C_LUT_LENGTH) != 24) {
      std::printf("FAIL W24 rec 0x%02X total != 24\n", 0x20 + r);
      ++g_fail;
    }
  }
  for (int r = 0; r < 5; ++r) {
    ++g_checks;
    if (recordTotal(A4_UC8279C_WAVE_W37F[r], A4_UC8279C_LUT_LENGTH) != 36) {
      std::printf("FAIL W37F rec 0x%02X total != 36\n", 0x20 + r);
      ++g_fail;
    }
  }
}

int main() {
  // W37 must be byte-identical to the FAST table (the "一字节不动" clause).
  const uint8_t* const fast[5] = {A4_UC8279C_FAST_LUT_20, A4_UC8279C_FAST_LUT_21, A4_UC8279C_FAST_LUT_22,
                                  A4_UC8279C_FAST_LUT_23, A4_UC8279C_FAST_LUT_24};
  for (int r = 0; r < 5; ++r) {
    for (int i = 0; i < A4_UC8279C_LUT_LENGTH; ++i) {
      ++g_checks;
      if (A4_UC8279C_WAVE_W37[r][i] != fast[r][i]) fail("W37", r, i, A4_UC8279C_WAVE_W37[r][i], fast[r][i]);
    }
  }

  checkBank("W18", A4_UC8279C_WAVE_W18, fast, 1, 2);
  checkBank("W24", A4_UC8279C_WAVE_W24, fast, 2, 3);

  // W37F is the FULL bank scaled to ~37 frames: levels must match the FULL
  // table, only the 6-bit frame counts move (x37/62).
  const uint8_t* const full[5] = {A4_UC8279C_LUT_20, A4_UC8279C_LUT_21, A4_UC8279C_LUT_22,
                                  A4_UC8279C_LUT_23, A4_UC8279C_LUT_24};
  checkBank("W37F", A4_UC8279C_WAVE_W37F, full, 37, 62);
  // 41c-R2: real page-turn table (Gray3) draft + the 6-bit encoding itself.
  checkGray3Draft();
  checkFrameEncoding();
  // Full-drive total must land near 37 frames (FULL is 62).
  int w37fTotal = 0;
  for (int g = 0; g + 7 <= A4_UC8279C_LUT_LENGTH; g += 7)
    for (int k = 1; k <= 4; ++k) w37fTotal += A4_UC8279C_WAVE_W37F[1][g + k] & 0x3f;
  ++g_checks;
  if (w37fTotal < 34 || w37fTotal > 38) {
    std::printf("FAIL W37F total frames %d not ~37\n", w37fTotal);
    ++g_fail;
  }

  // Phase-length telemetry: 0x21..0x24 frames must match the advertised numbers.
  auto frames21 = [](const uint8_t* const* bank) { return bank[1][1] & 0x3f; };
  ++g_checks;
  if (frames21(A4_UC8279C_WAVE_W18) != A4_UC8279C_W18_FRAMES) {
    std::printf("FAIL W18 frames %d != %d\n", frames21(A4_UC8279C_WAVE_W18), A4_UC8279C_W18_FRAMES);
    ++g_fail;
  }
  ++g_checks;
  if (frames21(A4_UC8279C_WAVE_W24) != A4_UC8279C_W24_FRAMES) {
    std::printf("FAIL W24 frames %d != %d\n", frames21(A4_UC8279C_WAVE_W24), A4_UC8279C_W24_FRAMES);
    ++g_fail;
  }
  ++g_checks;
  if (frames21(A4_UC8279C_WAVE_W37) != A4_UC8279C_W37_FRAMES) {
    std::printf("FAIL W37 frames %d != %d\n", frames21(A4_UC8279C_WAVE_W37), A4_UC8279C_W37_FRAMES);
    ++g_fail;
  }

  std::printf("\n%u checks, %d failures\n", g_checks, g_fail);
  // Print each bank's record 0x21 so the receipt can quote the real bytes.
  auto dump = [](const char* n, const uint8_t* const* bank) {
    std::printf("%s 0x21 =", n);
    for (int i = 0; i < 7; ++i) std::printf(" %02X", bank[1][i]);
    std::printf("  (frames %d)\n", bank[1][1] & 0x3f);
  };
  dump("W18", A4_UC8279C_WAVE_W18);
  dump("W24", A4_UC8279C_WAVE_W24);
  dump("W37", A4_UC8279C_WAVE_W37);
  return g_fail == 0 ? 0 : 1;
}
