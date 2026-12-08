#pragma once

// EEGO A4 UC8279C waveform tables, from stock firmware V1.0.3. Full and fast
// refresh write all 49 bytes of each record to controller registers
// 0x20..0x24; grayscale uses its own five 42-byte records.
// Full bank SHA-256:  1ed90690ea30f78caf3e89c96693314e60023dcb9bc0257099d56fadc0ae1ed0
// Fast bank SHA-256:  8787387877ad955c642dca962efa9f4e792b52e668fa4efb8dcf729f191b632d
// (stock bank; A4_UC8279C_FAST_LUT_24 below differs from it, so the table no longer matches)

#include <Arduino.h>

namespace freeink {

constexpr uint8_t A4_UC8279C_LUT_LENGTH = 49;

constexpr uint8_t A4_UC8279C_LUT_20[A4_UC8279C_LUT_LENGTH] = {
    0x01, 0x18, 0x04, 0x0e, 0x0a, 0x01, 0x01, 0x01, 0x0a, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_LUT_21[A4_UC8279C_LUT_LENGTH] = {
    0x01, 0x58, 0x04, 0x8e, 0x8a, 0x01, 0x01, 0x01, 0x0a, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_LUT_22[A4_UC8279C_LUT_LENGTH] = {
    0x01, 0x18, 0x04, 0x8e, 0x8a, 0x01, 0x01, 0x01, 0x0a, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_LUT_23[A4_UC8279C_LUT_LENGTH] = {
    0x01, 0x18, 0x04, 0x4e, 0x0a, 0x01, 0x01, 0x01, 0x4a, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_LUT_24[A4_UC8279C_LUT_LENGTH] = {
    0x01, 0x98, 0x04, 0x4e, 0x0a, 0x01, 0x01, 0x01, 0x4a, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};

// Stock V1.0.3 production fast (DU) waveform, "DU-factory-previous": one
// 36-frame phase per record (pixels changing to white or black are driven
// there; pixels staying white are not driven). The rest of each 49-byte record
// is zero. Stock re-drives pixels staying black (0x24 byte 1 = 0x64); here they
// hold like staying-white pixels (0x24), so unchanged black UI is not driven
// again on every fast repaint.
constexpr uint8_t A4_UC8279C_FAST_LUT_20[A4_UC8279C_LUT_LENGTH] = {0x01, 0x32, 0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_FAST_LUT_21[A4_UC8279C_LUT_LENGTH] = {0x01, 0x24, 0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_FAST_LUT_22[A4_UC8279C_LUT_LENGTH] = {0x01, 0xa4, 0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_FAST_LUT_23[A4_UC8279C_LUT_LENGTH] = {0x01, 0x64, 0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_FAST_LUT_24[A4_UC8279C_LUT_LENGTH] = {0x01, 0x24, 0x00, 0x00, 0x00, 0x01, 0x01};

// --- 41c-R1/R2: frame-count-scaled waveforms --------------------------------
// W18 (half, ~227 ms at the old 12.6 ms/frame anchor) and W24 (two thirds) are
// the FAST table with ONLY the 6-bit frame count scaled; every byte's 2-bit
// level is carried over bit-for-bit, so the electrical bit pattern is untouched
// and only the phase length shrinks. 41c-R2 note: an anti-aliased page turn on
// this panel commits through the Gray3 transition table, NOT this bank; these
// two only serve B/W-only paints. The reader's draft is applied to Gray3 by
// scaleGray3Frames() below. W37 is the FAST table itself (36 frames on
// 0x21..0x24, 50 on 0x20) and stays byte-identical.
// Speed anchor: ~12.6 ms/frame -> 18f ~227 ms, 24f ~303 ms, 36f ~453-467 ms.
// The 6-bit / 2-bit split is the same one loadHalfFullLut() relies on:
// (b & 0xc0) is the drive level, (b & 0x3f) the frame count.
constexpr uint8_t scaleFastFrames(uint8_t b, uint32_t num, uint32_t den) {
  if ((b & 0x3fu) == 0u) return b;  // unused phase: keep it empty, do not invent a frame
  const uint8_t level = static_cast<uint8_t>(b & 0xc0u);
  uint32_t f = static_cast<uint32_t>(b & 0x3fu) * num;
  f = (f + den / 2) / den;  // round to nearest; a used phase never collapses to zero
  if (f < 1u) f = 1u;
  if (f > 0x3fu) f = 0x3fu;
  return static_cast<uint8_t>(level | f);
}

// W18 = FAST x 1/2
constexpr uint8_t A4_UC8279C_W18_LUT_20[A4_UC8279C_LUT_LENGTH] = {0x01, scaleFastFrames(0x32, 1, 2),
                                                                  0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W18_LUT_21[A4_UC8279C_LUT_LENGTH] = {0x01, scaleFastFrames(0x24, 1, 2),
                                                                  0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W18_LUT_22[A4_UC8279C_LUT_LENGTH] = {0x01, scaleFastFrames(0xa4, 1, 2),
                                                                  0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W18_LUT_23[A4_UC8279C_LUT_LENGTH] = {0x01, scaleFastFrames(0x64, 1, 2),
                                                                  0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W18_LUT_24[A4_UC8279C_LUT_LENGTH] = {0x01, scaleFastFrames(0x24, 1, 2),
                                                                  0x00, 0x00, 0x00, 0x01, 0x01};

// W24 = FAST x 2/3
constexpr uint8_t A4_UC8279C_W24_LUT_20[A4_UC8279C_LUT_LENGTH] = {0x01, scaleFastFrames(0x32, 2, 3),
                                                                  0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W24_LUT_21[A4_UC8279C_LUT_LENGTH] = {0x01, scaleFastFrames(0x24, 2, 3),
                                                                  0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W24_LUT_22[A4_UC8279C_LUT_LENGTH] = {0x01, scaleFastFrames(0xa4, 2, 3),
                                                                  0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W24_LUT_23[A4_UC8279C_LUT_LENGTH] = {0x01, scaleFastFrames(0x64, 2, 3),
                                                                  0x00, 0x00, 0x00, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W24_LUT_24[A4_UC8279C_LUT_LENGTH] = {0x01, scaleFastFrames(0x24, 2, 3),
                                                                  0x00, 0x00, 0x00, 0x01, 0x01};

// Nominal phase length (0x21..0x24) of each bank; the driver's log/telemetry
// anchor. W37 == the FAST table, so its 36 is also A4_UC8279C_FAST_FRAMES.
constexpr uint8_t A4_UC8279C_W18_FRAMES = 18;
constexpr uint8_t A4_UC8279C_W24_FRAMES = 24;
constexpr uint8_t A4_UC8279C_W37_FRAMES = 36;

// W37F — full-drive refine bank (~37 frames, ~467 ms). The FAST table above is
// DIFFERENTIAL: it drives only pixels that change, so re-sending the same page
// through it washes nothing. To actually clear residual the refine must drive
// EVERY pixel, which only the full bank does. This table scales the stock FULL
// bank (62 frames) to 37 frames (x37/62) while preserving each byte's 2-bit
// level, giving a full-drive wash at ~467 ms instead of the 62-frame ~780 ms.
// Selected only by the reader's idle refine; never on a normal fast paint.
constexpr uint8_t A4_UC8279C_W37F_LUT_20[A4_UC8279C_LUT_LENGTH] = {
    0x01, scaleFastFrames(0x18, 37, 62), scaleFastFrames(0x04, 37, 62), scaleFastFrames(0x0e, 37, 62),
    scaleFastFrames(0x0a, 37, 62), 0x01, 0x01, 0x01, scaleFastFrames(0x0a, 37, 62), 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W37F_LUT_21[A4_UC8279C_LUT_LENGTH] = {
    0x01, scaleFastFrames(0x58, 37, 62), scaleFastFrames(0x04, 37, 62), scaleFastFrames(0x8e, 37, 62),
    scaleFastFrames(0x8a, 37, 62), 0x01, 0x01, 0x01, scaleFastFrames(0x0a, 37, 62), 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W37F_LUT_22[A4_UC8279C_LUT_LENGTH] = {
    0x01, scaleFastFrames(0x18, 37, 62), scaleFastFrames(0x04, 37, 62), scaleFastFrames(0x8e, 37, 62),
    scaleFastFrames(0x8a, 37, 62), 0x01, 0x01, 0x01, scaleFastFrames(0x0a, 37, 62), 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W37F_LUT_23[A4_UC8279C_LUT_LENGTH] = {
    0x01, scaleFastFrames(0x18, 37, 62), scaleFastFrames(0x04, 37, 62), scaleFastFrames(0x4e, 37, 62),
    scaleFastFrames(0x0a, 37, 62), 0x01, 0x01, 0x01, scaleFastFrames(0x4a, 37, 62), 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};
constexpr uint8_t A4_UC8279C_W37F_LUT_24[A4_UC8279C_LUT_LENGTH] = {
    0x01, scaleFastFrames(0x98, 37, 62), scaleFastFrames(0x04, 37, 62), scaleFastFrames(0x4e, 37, 62),
    scaleFastFrames(0x0a, 37, 62), 0x01, 0x01, 0x01, scaleFastFrames(0x4a, 37, 62), 0x00, 0x00, 0x00, 0x01, 0x01, 0x01};

// Pointer banks for the driver: bank[0..4] == records for 0x20..0x24.
constexpr const uint8_t* const A4_UC8279C_WAVE_W18[5] = {A4_UC8279C_W18_LUT_20, A4_UC8279C_W18_LUT_21,
                                                        A4_UC8279C_W18_LUT_22, A4_UC8279C_W18_LUT_23,
                                                        A4_UC8279C_W18_LUT_24};
constexpr const uint8_t* const A4_UC8279C_WAVE_W24[5] = {A4_UC8279C_W24_LUT_20, A4_UC8279C_W24_LUT_21,
                                                        A4_UC8279C_W24_LUT_22, A4_UC8279C_W24_LUT_23,
                                                        A4_UC8279C_W24_LUT_24};
constexpr const uint8_t* const A4_UC8279C_WAVE_W37[5] = {A4_UC8279C_FAST_LUT_20, A4_UC8279C_FAST_LUT_21,
                                                        A4_UC8279C_FAST_LUT_22, A4_UC8279C_FAST_LUT_23,
                                                        A4_UC8279C_FAST_LUT_24};
constexpr const uint8_t* const A4_UC8279C_WAVE_W37F[5] = {A4_UC8279C_W37F_LUT_20, A4_UC8279C_W37F_LUT_21,
                                                         A4_UC8279C_W37F_LUT_22, A4_UC8279C_W37F_LUT_23,
                                                         A4_UC8279C_W37F_LUT_24};

// Stock 4-gray image waveform: five 42-byte records loaded to 0x20-0x24, the
// "Factory B" profile of stock V1.0.3 (byte-identical in v1.3.0). Absolute
// selectors: the pixel's 2-bit level is (DTM1, DTM2) = (MSB, LSB), uninverted.
// SHA-256: c38ac9c0085d1fe35c50d3632e8d58474a59093a9b03ce25adc84929ffab731b
constexpr uint8_t A4_UC8279C_GRAY_RECORD_LENGTH = 42;
constexpr uint8_t A4_UC8279C_GRAY_LUT[5 * A4_UC8279C_GRAY_RECORD_LENGTH] = {
    // 0x20 VCOM
    0x01, 0x08, 0x0b, 0x02, 0x03, 0x01, 0x01, 0x01, 0x0c, 0x02, 0x07, 0x02, 0x01, 0x01,
    0x01, 0x01, 0x00, 0x02, 0x00, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // 0x21
    0x01, 0x08, 0x0b, 0x02, 0x03, 0x01, 0x01, 0x01, 0x4c, 0x02, 0x87, 0x82, 0x01, 0x01,
    0x01, 0x81, 0x00, 0x82, 0x00, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // 0x22
    0x01, 0x88, 0x0b, 0x82, 0x03, 0x01, 0x01, 0x01, 0x4c, 0x82, 0x07, 0x02, 0x01, 0x01,
    0x01, 0x01, 0x00, 0x02, 0x00, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // 0x23
    0x01, 0x88, 0x0b, 0x02, 0x03, 0x01, 0x01, 0x01, 0x4c, 0x82, 0x07, 0x82, 0x01, 0x01,
    0x01, 0x01, 0x00, 0x02, 0x00, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    // 0x24
    0x01, 0x88, 0x8b, 0x82, 0x03, 0x01, 0x01, 0x01, 0x4c, 0x02, 0x47, 0x02, 0x01, 0x01,
    0x01, 0x01, 0x00, 0x42, 0x00, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

// Stock V1.0.3 reader "Gray3" transition waveform: one record per register
// 0x20..0x24 (the rest of each 49-byte record is zero), with 0x50 = 0x00. Each
// pixel's 2-bit code (DTM1, DTM2) selects a register: 00 -> 0x21 hold,
// 10 -> 0x22 black, 01 -> 0x23 gray, 11 -> 0x24 white-clear, as a transition
// from the frame already on the panel. Stock patches a few frame counts per
// page; see the A4_UC8279C_GRAY3_* values below.
constexpr uint8_t A4_UC8279C_GRAY3_RECORD_LENGTH = 14;
constexpr uint8_t A4_UC8279C_GRAY3_TRANSITION_LUT[5][A4_UC8279C_GRAY3_RECORD_LENGTH] = {
    {0x01, 0x02, 0x10, 0x00, 0x00, 0x01, 0x01, 0x01, 0x0e, 0x00, 0x00, 0x00, 0x01, 0x01},
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    {0x01, 0x52, 0x00, 0x00, 0x00, 0x01, 0x01, 0x01, 0x02, 0x10, 0x00, 0x00, 0x01, 0x01},
    {0x01, 0x45, 0x0d, 0x00, 0x00, 0x01, 0x01, 0x01, 0x02, 0x10, 0x00, 0x00, 0x01, 0x01},
    {0x01, 0x82, 0x96, 0x00, 0x00, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00, 0x00, 0x01, 0x01}};
// Stock's per-page patches: no white-clear pixels -> 0x24[2] = 0x90; no black
// pixels -> 0x22[1] = 0x4e and 0x23[2] = 0x09.
constexpr uint8_t A4_UC8279C_GRAY3_NO_WHITE_CLEAR = 0x90;
constexpr uint8_t A4_UC8279C_GRAY3_NO_BLACK_DRIVE = 0x4e;
constexpr uint8_t A4_UC8279C_GRAY3_NO_BLACK_GRAY = 0x09;

// 41c-R2: the reader's real page-turn waveform is this Gray3 transition table,
// which is differential (unchanged white/middle pixels hold). Drafting it means
// shortening each 7-byte group's four frame fields, exactly like the FAST banks:
// levels stay bit-for-bit, unused (0) slots stay unused, a used slot never
// collapses to 0. Applied AFTER the per-page patches above, so a patched slot
// is scaled too. 14 bytes = two groups, hence the 7-byte stride.
constexpr void scaleGray3Frames(uint8_t* record, uint32_t num, uint32_t den) {
  for (uint8_t g = 0; g + 7 <= A4_UC8279C_GRAY3_RECORD_LENGTH; g += 7) {
    for (uint8_t k = 1; k <= 4; ++k) record[g + k] = scaleFastFrames(record[g + k], num, den);
  }
}

}  // namespace freeink
