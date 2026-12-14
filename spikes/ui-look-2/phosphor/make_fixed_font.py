#!/usr/bin/env python3
"""Builds the "KERN Fixed" display faces from the OLED bitmap fonts (X11 misc-fixed, public domain),
so the big screen draws the very glyphs the Q-Link OLEDs draw, at integer multiples.

  python3 spikes/ui-look-2/phosphor/make_fixed_font.py

Reads kern/surface/fonts/font_large.hpp (6x13 bold) and font_small.hpp (5x7), writes
fonts/KernFixed-13B.ttf and fonts/KernFixed-7.ttf. One OLED pixel = 100 font units; the em is the
cell height, so CSS font-size 26px (13 x 2) or 14px (7 x 2) puts one OLED pixel on 2 x 2 screen
pixels. Outlines are the union of the pixel squares (shared edges cancel), so no seams at any scale.
Extra glyphs not in ASCII (middle dot, arrow, diamond, triangle) are drawn here in the same grid.
"""
import os, re, sys
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.abspath(os.path.join(HERE, "..", "..", ".."))
U = 100


def read_rows(path, h):
    src = open(path).read()
    body = src[src.index("{") + 1: src.index("};")]
    vals = [int(v, 16) for v in re.findall(r"0x([0-9A-Fa-f]{2})", body)]
    assert len(vals) == 95 * h, (path, len(vals))
    return {32 + i: vals[i * h:(i + 1) * h] for i in range(95)}


def outline(bitmap, w, h, ascent):
    """bitmap: list of h row masks (MSB = left). Returns closed loops in font units (y up)."""
    on = {(x, y) for y in range(h) for x in range(w) if bitmap[y] & (0x80 >> x)}
    edges = {}
    for (x, y) in on:
        # clockwise in y-down pixel space -> counter-clockwise once flipped; TrueType wants clockwise
        # outer contours with y up, so walk each square counter-clockwise in y-down space.
        pts = [(x, y), (x, y + 1), (x + 1, y + 1), (x + 1, y)]
        for a, b in zip(pts, pts[1:] + pts[:1]):
            if (b, a) in edges:
                del edges[(b, a)]
            else:
                edges[(a, b)] = True
    nxt = {}
    for a, b in edges:
        nxt.setdefault(a, []).append(b)
    loops = []
    while nxt:
        start = next(iter(nxt))
        loop, cur = [start], start
        while True:
            b = nxt[cur].pop()
            if not nxt[cur]:
                del nxt[cur]
            if b == start:
                break
            loop.append(b)
            cur = b
        # drop collinear points
        clean = []
        n = len(loop)
        for i in range(n):
            p0, p1, p2 = loop[i - 1], loop[i], loop[(i + 1) % n]
            if (p1[0] - p0[0]) * (p2[1] - p1[1]) != (p1[1] - p0[1]) * (p2[0] - p1[0]):
                clean.append(p1)
        loops.append([(px * U, (ascent - py) * U) for px, py in clean])
    return loops


def extra_glyphs(w, h, ascent):
    """Glyphs drawn on the cell grid: rows as strings, '#' = on. Vertically centred on the x-height."""
    big = h >= 13
    mid = ascent - (4 if big else 3)          # a row near the middle of the capitals
    def at(rows, top):
        g = [0] * h
        for j, r in enumerate(rows):
            m = 0
            for i, ch in enumerate(r):
                if ch == "#":
                    m |= 0x80 >> i
            if 0 <= top + j < h:
                g[top + j] = m
        return g
    if big:
        dot = at(["..##..", "..##.."], mid - 1)
        arrow = at(["...#..", "....#.", "######", "....#.", "...#.."], mid - 2)
        diamond = at(["..#...", ".###..", "#####.", ".###..", "..#..."], mid - 2)
        tri = at(["#.....", "##....", "###...", "####..", "###...", "##....", "#....."], mid - 3)
    else:
        dot = at(["..#.."], mid)
        arrow = at(["..#..", "...#.", "#####", "...#.", "..#.."], mid - 2)
        diamond = at(["..#..", ".###.", "#####", ".###.", "..#.."], mid - 2)
        tri = at(["#....", "##...", "###..", "##...", "#...."], mid - 2)
    return {0x00B7: dot, 0x2192: arrow, 0x25C6: diamond, 0x25B6: tri}


def build(hpp, w, h, ascent, family, out):
    glyphs_bits = read_rows(os.path.join(ROOT, "kern/surface/fonts", hpp), h)
    glyphs_bits.update(extra_glyphs(w, h, ascent))
    names = {cp: ("space" if cp == 32 else "uni%04X" % cp) for cp in glyphs_bits}
    order = [".notdef"] + [names[cp] for cp in sorted(glyphs_bits)]
    fb = FontBuilder(h * U, isTTF=True)
    fb.setupGlyphOrder(order)
    fb.setupCharacterMap({cp: names[cp] for cp in glyphs_bits})
    glyf = {}
    pen = TTGlyphPen(None)
    pen.moveTo((0, 0)); pen.lineTo((0, ascent * U)); pen.lineTo((w * U, ascent * U)); pen.lineTo((w * U, 0)); pen.closePath()
    glyf[".notdef"] = pen.glyph()
    for cp, bits in glyphs_bits.items():
        pen = TTGlyphPen(None)
        for loop in outline(bits, w, h, ascent):
            pen.moveTo(loop[0])
            for p in loop[1:]:
                pen.lineTo(p)
            pen.closePath()
        glyf[names[cp]] = pen.glyph()
    fb.setupGlyf(glyf)
    fb.setupHorizontalMetrics({n: (w * U, 0) for n in order})
    fb.setupHorizontalHeader(ascent=ascent * U, descent=-(h - ascent) * U)
    fb.setupNameTable({"familyName": family, "styleName": "Regular",
                       "copyright": "Glyphs: X11 misc-fixed, public domain. Outlines generated for KERN.",
                       "licenseDescription": "Public domain (misc-fixed: 'Public domain font. Share and enjoy.')"})
    fb.setupOS2(sTypoAscender=ascent * U, sTypoDescender=-(h - ascent) * U, usWinAscent=ascent * U,
                usWinDescent=(h - ascent) * U, sxHeight=(5 if h < 13 else 7) * U, sCapHeight=(6 if h < 13 else 9) * U)
    fb.setupPost(isFixedPitch=1)
    fb.save(out)
    print("wrote", out)


if __name__ == "__main__":
    build("font_large.hpp", 6, 13, 11, "KERN Fixed 13B", os.path.join(HERE, "fonts/KernFixed-13B.ttf"))
    build("font_small.hpp", 5, 7, 6, "KERN Fixed 7", os.path.join(HERE, "fonts/KernFixed-7.ttf"))


def emit_js(out):
    """The raw OLED glyph rows as JS, for the OLED twin renderer (oled.js) in the mocks."""
    big = read_rows(os.path.join(ROOT, "kern/surface/fonts/font_large.hpp"), 13)
    small = read_rows(os.path.join(ROOT, "kern/surface/fonts/font_small.hpp"), 7)
    with open(out, "w") as f:
        f.write("// Generated by make_fixed_font.py from kern/surface/fonts (X11 misc-fixed, public domain).\n")
        f.write("const OLED_FONT_LARGE = {w:6, h:13, rows:%s};\n" % [big[c] for c in range(32, 127)])
        f.write("const OLED_FONT_SMALL = {w:5, h:7, rows:%s};\n" % [small[c] for c in range(32, 127)])
    print("wrote", out)


if __name__ == "__main__":
    emit_js(os.path.join(HERE, "oled-font.js"))
