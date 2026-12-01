#!/usr/bin/env python3
"""Add one glyph to a built-in TTF by copying its outline from a source face.

000-50x 41d-2: ui-hanzi.bin is frozen, so a missing symbol (U+25CF BLACK
CIRCLE, the `●` used by "● Risk:" / "● Reward:" in converted docs) is added to
builtin.ttf instead. builtin.ttf is the FAST face's primary cmap and the SD
faces' tier-1 vector source, so one added glyph covers both paths; the PIF1
bitmap supplement is untouched and its codepoint set does not change.

Usage:
  add_symbol_glyph.py <target.ttf> <source.ttc> <codepoint> [--face N]

The copy is outline-exact: the source glyph is drawn through a TTGlyphPen at
the target's units-per-em (both are 1000 here), so hinting-free vector output
is identical. Existing glyphs, their order and their metrics are untouched;
the new glyph is appended, keeping every pre-existing glyph id stable.
"""
import argparse
import sys

from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("target")
    ap.add_argument("source")
    ap.add_argument("codepoint", help="hex, e.g. 0x25CF")
    ap.add_argument("--face", type=int, default=0)
    args = ap.parse_args()

    cp = int(args.codepoint, 0)
    tgt = TTFont(args.target)
    src = TTFont(args.source, fontNumber=args.face)

    if cp in tgt.getBestCmap():
        print(f"U+{cp:04X} already present in {args.target}; nothing to do")
        return 0

    src_cmap = src.getBestCmap()
    if cp not in src_cmap:
        print(f"FATAL: U+{cp:04X} not in {args.source}", file=sys.stderr)
        return 1
    src_name = src_cmap[cp]

    tgt_upem = tgt["head"].unitsPerEm
    src_upem = src["head"].unitsPerEm
    scale = tgt_upem / src_upem

    src_glyph_set = src.getGlyphSet()
    pen = TTGlyphPen(src_glyph_set)
    src_glyph_set[src_name].draw(pen)
    glyph = pen.glyph()

    if scale != 1.0:
        # Both faces ship at 1000 upem today; scale defensively rather than
        # silently emitting a mis-sized glyph.
        from fontTools.pens.transformPen import TransformPen

        pen = TTGlyphPen(src_glyph_set)
        src_glyph_set[src_name].draw(TransformPen(pen, (scale, 0, 0, scale, 0, 0)))
        glyph = pen.glyph()

    new_name = f"uni{cp:04X}"
    # Append after every existing glyph so no glyph id shifts.
    glyph_order = tgt.getGlyphOrder()
    if new_name in glyph_order:
        print(f"FATAL: glyph name {new_name} already exists", file=sys.stderr)
        return 1
    glyph_order.append(new_name)
    tgt.setGlyphOrder(glyph_order)
    tgt["glyf"][new_name] = glyph
    tgt["glyf"].glyphs[new_name] = glyph

    src_adv, src_lsb = src["hmtx"][src_name]
    adv = int(round(src_adv * scale))
    lsb = int(round(src_lsb * scale))
    tgt["hmtx"][new_name] = (adv, lsb)
    tgt["hmtx"].metrics[new_name] = (adv, lsb)

    for table in tgt["cmap"].tables:
        if table.isUnicode() and cp <= 0xFFFF:
            table.cmap[cp] = new_name

    # Vertical metrics (vhea/vmtx) are left exactly as found: the face ships a
    # vmtx that is one entry short of maxp and cannot be recompiled, and no
    # consumer on this target reads it. Leaving those tables unloaded makes
    # fontTools copy their original bytes through untouched.

    tgt["maxp"].numGlyphs = len(glyph_order)
    tgt.save(args.target)
    print(f"added U+{cp:04X} as {new_name} (adv={adv}, lsb={lsb}) -> {args.target}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
