#!/bin/bash
# Rebuild assets/fonts/builtin-cjk.ttf from upstream Noto sources.
#
# Why two sources: Noto Sans SC (CJK build) carries 176 of the IPA block's
# codepoints but not the extended ones the dictionary needs (ʌ U+028C, ː U+02D0,
# ʰ U+02B0). The non-CJK Noto Sans sibling supplies U+0250-02FF; both are the
# same Adobe/Google OFL lineage with unitsPerEm 1000 and TrueType glyf outlines,
# so the glyphs merge without a format conversion.
#
# Requirements: python3 + fontTools 4.61.x (provides pyftsubset / pyftmerge
# entry points and fontTools.varLib.instancer / fontTools.merge modules).
#
# Usage:  bash assets/fonts/build-builtin-cjk.sh [workdir]
# The upstream TTFs are downloaded into workdir (default: /tmp/builtin-cjk-build)
# and kept there, so a re-run does not re-download.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
WORK="${1:-/tmp/builtin-cjk-build}"
mkdir -p "$WORK"
cd "$WORK"

SC_VF="NotoSansSC-VF.ttf"
SC_STATIC="NotoSansSC-Static-Regular.ttf"
NS_VF="NotoSans-VF.ttf"
NS_STATIC="NotoSans-Static-Regular.ttf"

fetch() {  # url dest
  [ -s "$2" ] || curl -fsSL --retry 3 --max-time 300 -o "$2" "$1"
  echo "  $2 $(wc -c <"$2") B  sha256 $(sha256sum "$2" | cut -c1-16)"
}

echo "[1/6] upstream"
fetch "https://cdn.jsdelivr.net/gh/google/fonts@main/ofl/notosanssc/NotoSansSC%5Bwght%5D.ttf" "$SC_VF"
fetch "https://cdn.jsdelivr.net/gh/google/fonts@main/ofl/notosans/NotoSans%5Bwdth,wght%5D.ttf" "$NS_VF"

echo "[2/6] static instances (not a format conversion: glyphs stay glyf)"
python3 -m fontTools.varLib.instancer "$SC_VF" wght=400 -o "$SC_STATIC" >/dev/null
python3 -m fontTools.varLib.instancer "$NS_VF" wght=400 wdth=100 -o "$NS_STATIC" >/dev/null

CPS="$ROOT/assets/fonts/builtin-cjk.cps.txt"
SUBSET_ARGS=(--no-hinting --layout-features='' --drop-tables+=GSUB,GPOS,GDEF,DSIG
             --name-IDs='*' --name-languages='*' --notdef-glyph --notdef-outline)

echo "[3/6] CJK subset (GB2312 L1 + ASCII + CJK punctuation + fullwidth + IPA blocks)"
# The CJK font has no IPA beyond 176 cps; requesting the blocks here is still
# correct (pyftsubset skips absent codepoints).
pyftsubset "$SC_STATIC" --unicodes-file="$CPS" --output-file=sc-part.ttf "${SUBSET_ARGS[@]}"

echo "[4/6] IPA part from Noto Sans (U+0250-02FF)"
pyftsubset "$NS_STATIC" --unicodes=U+0250-02FF --output-file=ipa-part.ttf "${SUBSET_ARGS[@]}"

echo "[5/6] merge glyf outlines (prune variable tables first: Merger cannot merge VarStore)"
python3 - "$WORK" <<'PY'
import sys
from fontTools.ttLib import TTFont
from fontTools.merge import Merger
w = sys.argv[1]
keep = {'GlyphOrder', 'head', 'hhea', 'maxp', 'OS/2', 'hmtx', 'cmap', 'loca', 'glyf', 'name', 'post'}
for src, dst in ((f'{w}/sc-part.ttf', f'{w}/sc-pruned.ttf'), (f'{w}/ipa-part.ttf', f'{w}/ipa-pruned.ttf')):
    f = TTFont(src)
    for t in list(f.keys()):
        if t not in keep:
            del f[t]
    f.save(dst)
Merger().merge([f'{w}/sc-pruned.ttf', f'{w}/ipa-pruned.ttf']).save(f'{w}/merged.ttf')
PY

echo "[6/6] final subset pass (drops merge leftovers) + checks"
pyftsubset merged.ttf --unicodes-file="$CPS" --output-file="$ROOT/assets/fonts/builtin-cjk.ttf" "${SUBSET_ARGS[@]}"

python3 - "$ROOT" <<'PY'
import hashlib, struct, sys
from fontTools.ttLib import TTFont
root = sys.argv[1]
p = f"{root}/assets/fonts/builtin-cjk.ttf"
raw = open(p, 'rb').read()
f = TTFont(p, lazy=True)
cm = f.getBestCmap()
assert raw[:4] == b'\x00\x01\x00\x00', 'sfntVersion is not 0x00010000'
assert 'glyf' in f and 'loca' in f and 'CFF ' not in f, 'not a TrueType glyf font'
missing = []
for hi in range(0xB0, 0xD8):
    for lo in range(0xA1, 0xFF):
        try:
            ch = bytes([hi, lo]).decode('gb2312')
        except UnicodeDecodeError:
            continue
        if ord(ch) not in cm:
            missing.append(ch)
assert not missing, f'GB2312 L1 missing: {missing[:8]}'
for cp in (0x028C, 0x0261, 0x02D0, 0x02B0, 0x3002, 0xFF0C, 0xFF0E, 0xFF1F):
    assert cp in cm, f'U+{cp:04X} missing'
print(f"  size {len(raw)} B  sha256 {hashlib.sha256(raw).hexdigest()}")
print(f"  glyphs {f['maxp'].numGlyphs}  cmap {len(cm)}  sfnt {raw[:4].hex()}")
PY
echo "OK -> $ROOT/assets/fonts/builtin-cjk.ttf"
