// 34-remoteproto: see remote_evt.h. Byte layout frozen in eego-handoff-01 §1.2.
#include "remote_evt.h"

#include <string.h>

static void put_u32le(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v & 0xFFu);
  p[1] = (uint8_t)((v >> 8) & 0xFFu);
  p[2] = (uint8_t)((v >> 16) & 0xFFu);
  p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

void remote_evt_encode(uint8_t* out, uint8_t event, uint8_t flags, uint32_t ts_ms, uint32_t param,
                       uint32_t seq) {
  // Zeroing guarantees reserved[22..23] and the ts high dword stay 0.
  memset(out, 0, REMOTE_EVT_LEN);
  out[0] = (uint8_t)REMOTE_EVT_MAGIC0;
  out[1] = (uint8_t)REMOTE_EVT_MAGIC1;
  out[2] = (uint8_t)REMOTE_EVT_OP;
  out[3] = (uint8_t)REMOTE_EVT_VER;
  out[4] = event;
  out[5] = flags;
  put_u32le(out + 6, ts_ms);  // ts low 4 bytes = millis()
  put_u32le(out + 10, 0u);    // ts high 4 bytes = 0
  put_u32le(out + 14, param);
  put_u32le(out + 18, seq);
  // out[22..23] left zero = reserved
}
