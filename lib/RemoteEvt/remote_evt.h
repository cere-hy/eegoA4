#pragma once

// 34-remoteproto: 24-byte remote-control frame encoder (device -> phone).
// Wire contract frozen in eego-handoff-01 §1 (byte-for-byte). Pure C so the
// host-side unit test can compile this file directly and compare real bytes.
//
//   [0]=0x50 [1]=0x52 [2]=0x1F [3]=1 [4]=event [5]=flags(0)
//   [6..13]=ts u64 LE (low 4 = millis(), high 4 = 0)
//   [14..17]=param u32 LE   [18..21]=seq u32 LE   [22..23]=reserved(0)
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define REMOTE_EVT_LEN 24u
#define REMOTE_EVT_MAGIC0 0x50u
#define REMOTE_EVT_MAGIC1 0x52u
#define REMOTE_EVT_OP 0x1Fu
#define REMOTE_EVT_VER 1u

// Event ids (frozen). EEGO this generation emits 1..11; 10/11 come from the
// under-screen physical keys (not IMU).
enum {
  REMOTE_EVT_PLAY = 1,
  REMOTE_EVT_PAUSE = 2,
  REMOTE_EVT_PREV = 3,
  REMOTE_EVT_NEXT = 4,
  REMOTE_EVT_VOL_UP = 5,
  REMOTE_EVT_VOL_DOWN = 6,
  REMOTE_EVT_PAGE = 7,
  REMOTE_EVT_BACK = 8,
  REMOTE_EVT_HOME = 9,
  REMOTE_EVT_TILT_L = 10,
  REMOTE_EVT_TILT_R = 11,
};

// param bit field: bit0..1 mode (0 video / 1 mouse), bit2..3 step (0 big/1 mid/2 small).
#define RM_PARAM_MODE_MASK 0x3u
#define RM_PARAM_STEP_SHIFT 2
// Mouse-mode param present on ev1/2/3..7/10/11 = 1 | (step << 2): big=1 mid=5 small=9.
static inline uint32_t rm_mode_param(uint8_t step) {
  return 1u | ((uint32_t)step << RM_PARAM_STEP_SHIFT);
}

// Encode one frame into out[REMOTE_EVT_LEN]. Caller owns the buffer.
// ts_ms: upper 32 bits are intentionally discarded (high 4 bytes written 0).
void remote_evt_encode(uint8_t* out, uint8_t event, uint8_t flags, uint32_t ts_ms, uint32_t param,
                       uint32_t seq);

#ifdef __cplusplus
}
#endif
