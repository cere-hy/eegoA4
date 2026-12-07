#!/usr/bin/env python3
"""41c-R1 waveform diff assertions. Run: python3 test/waveform/run_waveform.py

Compiles the production Uc8279cA4Luts.h (real constexpr tables) against a host
Arduino.h stub and runs the diff checks. Not a reimplementation: the C file
itself is the unit under test.
"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[2]
LUT_DIR = ROOT / "third_party/freeink-sdk/libs/display/FreeInkDisplay/src/lut"
TEST = Path(__file__).resolve().parent / "test_waveform_luts.cpp"
STUB = Path(__file__).resolve().parent / "stub"

with tempfile.TemporaryDirectory() as d:
    exe = Path(d) / "wave"
    cc = subprocess.run(
        ["c++", "-std=c++17", "-Wall", "-Wextra", "-I", str(STUB), "-I", str(LUT_DIR), str(TEST), "-o", str(exe)],
        capture_output=True, text=True)
    if cc.returncode != 0:
        print("COMPILE FAIL:\n", cc.stdout, cc.stderr)
        raise SystemExit(1)
    run = subprocess.run([str(exe)], capture_output=True, text=True)
    print(run.stdout)
    if run.stderr:
        print(run.stderr)
    raise SystemExit(run.returncode)
