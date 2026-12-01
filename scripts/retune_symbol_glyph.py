#!/usr/bin/env python3
"""Retune the U+25CF (●) glyph in builtin.ttf to a small text bullet.

000-51x 41d-2b. The 50x pass copied Noto CJK's full-width ● (advance 1000,
bbox 900x900 units, y -70..830). At reader sizes that is taller than the cap
height of the Latin text around it, so every bullet line grew and the book
re-paginated from 188 to 296 pages.

This rewrites that same glyph in place: a small circle centred on the x-height
midline, with the advanced width bounded well below a Latin em. Nothing else in
the face changes — the glyph order, every other outline, and every advance in
hmtx stay byte-identical.

Usage: python3 scripts/retune_symbol_glyph.py assets/fonts/builtin.ttf
"""

import math
import sys

from fontTools.ttLib import TTFont
from fontTools.ttLib.tables import ttProgram
from fontTools.ttLib.tables._g_l_y_f import Glyph, GlyphCoordinates

# --- the only knobs -------------------------------------------------------
ADVANCE = 400      # font units, 0.40 em (50x: 1000)
DIAMETER = 350     # font units, 0.35 em (50x: 900)
SIDEBEARING = (ADVANCE - DIAMETER) // 2
# Vertical centre: the face's own x-height midline (OS/2 sxHeight 543).
CENTRE_Y = 271
POINTS = 24        # polygon vertices; 12 is Noto's own, 24 is smoother at 8 px
# -------------------------------------------------------------------------

CODEPOINT = 0x25CF


def main(path: str) -> int:
    font = TTFont(path)
    upem = font["head"].unitsPerEm
    name = font.getBestCmap()[CODEPOINT]
    radius = DIAMETER / 2.0
    cx = SIDEBEARING + radius

    coords = []
    for i in range(POINTS):
        angle = 2.0 * math.pi * i / POINTS
        coords.append((round(cx + radius * math.cos(angle)), round(CENTRE_Y + radius * math.sin(angle))))

    glyph = Glyph()
    glyph.numberOfContours = 1
    glyph.coordinates = GlyphCoordinates(coords)
    glyph.flags = bytearray([1] * POINTS)  # all on-curve: a simple polygon
    glyph.endPtsOfContours = [POINTS - 1]
    glyph.program = ttProgram.Program()  # polygon needs no hinting
    glyph.recalcBounds(font["glyf"])
    font["glyf"][name] = glyph

    font["hmtx"][name] = (ADVANCE, SIDEBEARING)

    print(f"glyph {name}: advance {ADVANCE} (0.40 em of {upem}), "
          f"bbox x {glyph.xMin}..{glyph.xMax} y {glyph.yMin}..{glyph.yMax}")
    font.save(path)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1] if len(sys.argv) > 1 else "assets/fonts/builtin.ttf"))
