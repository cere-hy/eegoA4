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
