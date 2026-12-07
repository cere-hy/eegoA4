#!/usr/bin/env python3
"""34-remoteproto encoder vectors. Run: python3 test/remote_evt/test_remote_evt.py

Compiles the production remote_evt.c with a host C compiler and compares the
actual 24 bytes against the frozen handoff §1.5 vectors (no reimplementation of
the encoder under test — the C file itself produces every byte).
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
SRC = ROOT / "lib/RemoteEvt/remote_evt.c"
HDR = ROOT / "lib/RemoteEvt/remote_evt.h"

DRIVER = r"""
#include "remote_evt.h"
#include <stdio.h>
int main(void) {
  uint8_t b[REMOTE_EVT_LEN];
  int which;
  while (scanf("%d", &which) == 1) {
    unsigned ev, flags, ts, param, seq;
    if (scanf("%u %u %u %u %u", &ev, &flags, &ts, &param, &seq) != 5) return 2;
    remote_evt_encode(b, (uint8_t)ev, (uint8_t)flags, (uint32_t)ts, (uint32_t)param, (uint32_t)seq);
    for (unsigned i = 0; i < REMOTE_EVT_LEN; ++i) printf("%02X", b[i]);
    printf("\n");
  }
  return 0;
}
"""

# Oracle: independent byte construction (test side only), matching handoff §1.2 field table.
def want(ev, flags, ts, param, seq):
    b = bytearray(24)
    b[0], b[1], b[2], b[3], b[4], b[5] = 0x50, 0x52, 0x1F, 1, ev, flags
    b[6:10] = (ts & 0xFFFFFFFF).to_bytes(4, "little")
    b[10:14] = (0).to_bytes(4, "little")  # high dword always 0
    b[14:18] = (param & 0xFFFFFFFF).to_bytes(4, "little")
    b[18:22] = (seq & 0xFFFFFFFF).to_bytes(4, "little")
    # b[22:24] reserved stays 0
    return b.hex().upper()

# Handoff §1.5 frozen hex strings (space-separated in the doc) — hard anchor for the oracle.
HANDOFF_BASELINE = "50 52 1F 01 01 00 64 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00".replace(" ", "")
HANDOFF_MID5     = "50 52 1F 01 03 00 64 00 00 00 00 00 00 00 05 00 00 00 00 00 00 00 00 00".replace(" ", "")
HANDOFF_SMALL9   = "50 52 1F 01 03 00 64 00 00 00 00 00 00 00 09 00 00 00 00 00 00 00 00 00".replace(" ", "")

# Self-check: the oracle must reproduce the three handoff §1.5 literals exactly.
assert want(1, 0, 100, 0, 0) == HANDOFF_BASELINE, "oracle/base mismatch"
assert want(3, 0, 100, 5, 0) == HANDOFF_MID5, "oracle/mid5 mismatch"
assert want(3, 0, 100, 9, 0) == HANDOFF_SMALL9, "oracle/small9 mismatch"
print("ORACLE anchored to handoff §1.5 (3 literals) OK")

# (event, flags, ts_ms, param, seq)
VECTORS = [
    (1, 0, 100, 0, 0),          # handoff §1.5 baseline
    (3, 0, 100, 5, 0),          # handoff §1.5 mid step (mouse=1, param=5)
    (3, 0, 100, 9, 0),          # handoff §1.5 small step (param=9)
    (5, 0, 100, 0, 0),          # grid cell 3: ev5 param=0 (on-screen vol+)
    (6, 0, 100, 0, 0),          # grid cell 5: ev6 param=0 (on-screen vol-)
    # R7 §4 / R7-U3 — tilt ids in video mode (param=0). The encoder is mapping-
    # agnostic: both ids are frozen here regardless of which side key emits them
    # (R7-U3 swapped the video-mode pair; mouse mode and the encoder are unchanged).
    (10, 0, 100, 0, 0),         # TILT_L, video param=0
    (11, 0, 100, 0, 0),         # TILT_R, video param=0
    (10, 0, 100, 5, 0),         # R7: vol+ mouse mode, mid step (param=5)
    (11, 0, 100, 9, 0),         # R7: vol- mouse mode, small step (param=9)
    (11, 0, 100, 5, 0),         # R7: vol- mouse mode, mid step (param=5)
    (10, 0, 100, 9, 0),         # R7: vol+ mouse mode, small step (param=9)
    (8, 0, 100, 0, 0),          # 34-batch: ev8 param=0 (BACK short press)
    (7, 0, 0xFFFFFFFF, 1, 0xFFFFFFFF),  # ts high-dword discard + 32-bit wrap edges
]


def main():
    with tempfile.TemporaryDirectory() as d:
        d = Path(d)
        (d / "driver.c").write_text(DRIVER)
        (d / "remote_evt.h").write_text(HDR.read_text())
        exe = d / "drv"
        cc = subprocess.run(["cc", "-std=c11", "-I", str(d), str(SRC), str(d / "driver.c"), "-o", str(exe)],
                            capture_output=True, text=True)
        if cc.returncode != 0:
            print("COMPILE FAIL:\n", cc.stderr)
            raise SystemExit(1)

        payload = "".join(f"0 {e} {f} {ts} {p} {s}\n" for (e, f, ts, p, s) in VECTORS)
        run = subprocess.run([str(exe)], input=payload, capture_output=True, text=True)
        lines = [ln for ln in run.stdout.splitlines() if ln.strip()]
        assert len(lines) == len(VECTORS), f"got {len(lines)} lines, want {len(VECTORS)}"

        ok = 0
        for args, actual in zip(VECTORS, lines):
            e, f, ts, p, s = args
            expected = want(e, f, ts, p, s)
            tag = f"event={e} ts={ts} param={p} seq={s}"
            if actual == expected and len(actual) == 48:
                ok += 1
                print(f"PASS {tag}")
            else:
                print(f"FAIL {tag}\n  want {expected}\n  got  {actual} (len={len(actual)})")
        print(f"\n{ok}/{len(VECTORS)} vectors pass")
        raise SystemExit(0 if ok == len(VECTORS) else 1)


if __name__ == "__main__":
    main()
