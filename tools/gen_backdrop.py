#!/usr/bin/env python3
"""Generate v13 backdrop, logo and shadow tiles (src/backdrop.h).

Backdrop is a static BG_B tilemap, 40x28: gradient sky, horizon
glow, perspective checker arena floor (checker width grows toward
the viewer), gold dojo ring ellipse, dark panel rows at the bottom
for the HUD. Palette 0 indices (see pal_bg in src/main.c):
0 deep navy, 1 sky low, 2 sky mid, 3 horizon glow, 4 floor light,
8 gold ring, 9 floor dark, 10 floor mid, 11 panel, 12 shadow.

Logo: SEGABASH in chunky 16x16 letters (8x8 font scaled 2x),
palette 3 gold ramp: 1 outline, 4/5 fill, 6 top light, 7 sparkle.
Unique letters only, S/E/G/A/B/H.

Shadow: flat ellipse sprites 32x16 and 16x8, palette 0 index 12
baked as index 1 so the sprite palette picks the darkness
(PAL0 index 1 is sky low, too light; main.c uses a dedicated
palette slot, see shadow palette note there). Actually pixels use
index 12 directly and the sprite uses PAL0.

Unique tiles are deduplicated; the count is printed and must fit
the free VRAM after sphere tiles and the line pool (86 tiles).
"""
import math
import pathlib

W, H = 40, 28

# 8x8 block font for the logo letters, rows top to bottom.
FONT = {
    "S": [".######.", "#......#", "#.......", ".#####..",
          "......#.", "#......#", ".######.", "........"],
    "E": ["########", "#.......", "#.......", "######..",
          "#.......", "#.......", "########", "........"],
    "G": [".######.", "#......#", "#.......", "#...####",
          "#......#", "#......#", ".######.", "........"],
    "A": [".######.", "#......#", "#......#", "########",
          "#......#", "#......#", "#......#", "........"],
    "B": ["#######.", "#......#", "#......#", "#######.",
          "#......#", "#......#", "#######.", "........"],
    "H": ["#......#", "#......#", "#......#", "########",
          "#......#", "#......#", "#......#", "........"],
}
LOGO = "SEGABASH"


def backdrop_px(x, y):
    """Palette 0 index for backdrop pixel x,y (320x224)."""
    row = y // 8
    if row >= 25:
        return 11                      # HUD panel
    if row >= 19:
        # Perspective checker floor. Bands grow toward viewer:
        # rows 19,20,21-22,23-24 with checker widths 1,1,2,3 cells.
        if row == 19:
            band, cw = 0, 1
        elif row == 20:
            band, cw = 1, 1
        elif row <= 22:
            band, cw = 2, 2
        else:
            band, cw = 3, 2
        # Dojo ring ellipse over the floor.
        dx = (x - 160) / 102.0
        dy = (y - 190) / 16.0
        d = dx * dx + dy * dy
        if 0.86 < d < 1.0:
            return 8
        if y % 8 == 0 and row in (19, 21, 23):
            return 9                   # grout line at band top
        cell = (x // 8) // cw
        if (x // 8) % cw == 0 and x % 8 == 0 and cw > 1:
            return 9                   # vertical grout
        light = (cell + band) % 2 == 0
        if row >= 23:
            return 4 if light else 10
        return 10 if light else 9
    if row == 18:
        return 3                       # horizon glow
    if row >= 16:
        return 2
    if row == 15:
        return 2 if (x + y) % 2 else 1   # dither step
    if row >= 9:
        return 1
    if row == 8:
        return 1 if (x + y) % 2 else 0   # dither step
    return 0


def logo_px(letter, x, y):
    """16x16 logo letter pixel, palette 3 index or 0."""
    fx, fy = x // 2, y // 2
    glyph = FONT[letter]
    if glyph[fy][fx] != "#":
        # Outline: empty pixel next to a filled one.
        for ddx, ddy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
            nx, ny = fx + ddx, fy + ddy
            if 0 <= nx < 8 and 0 <= ny < 8 and glyph[ny][nx] == "#":
                return 1
        return 0
    if fy == 0:
        return 6                       # top light
    if fx == 0:
        return 5
    return 4


def shadow_px(w, h, x, y):
    dx = (x - (w - 1) / 2.0) / (w / 2.0)
    dy = (y - (h - 1) / 2.0) / (h / 2.0)
    d = dx * dx + dy * dy
    if d > 1.0:
        return 0
    return 12 if d < 0.55 else 13      # dark core, softer edge


def tile_words(px):
    """8x8 pixel grid (list of rows) to 8 tile words."""
    words = []
    for row in px:
        w = 0
        for v in row:
            w = (w << 4) | v
        words.append(w)
    return tuple(words)


def main():
    tiles = []
    index = {}

    def add(px):
        t = tile_words(px)
        if t not in index:
            index[t] = len(tiles)
            tiles.append(t)
        return index[t]

    # Backdrop map.
    bmap = []
    for ty in range(H):
        for tx in range(W):
            px = [[backdrop_px(tx * 8 + x, ty * 8 + y)
                   for x in range(8)] for y in range(8)]
            bmap.append(add(px))
    backdrop_count = len(tiles)

    # Logo letter tiles: each letter 2x2 tiles, column major for
    # BG map placement we just need the four tile indices in
    # reading order (TL, TR, BL, BR) per unique letter.
    logo_tiles = {}
    for letter in sorted(set(LOGO)):
        quads = []
        for qy in (0, 8):
            for qx in (0, 8):
                px = [[logo_px(letter, qx + x, qy + y)
                       for x in range(8)] for y in range(8)]
                quads.append(add(px))
        logo_tiles[letter] = quads
    logo_count = len(tiles) - backdrop_count

    # Shadow sprites: 32x16 (4x2 tiles, sprite column major) and
    # 16x8 (2x1). Sprite tiles are column major.
    shadow = {}
    for name, (w, h) in (("shadow32", (32, 16)), ("shadow16", (16, 8))):
        first = None
        for tx in range(w // 8):
            for ty in range(h // 8):
                px = [[shadow_px(w, h, tx * 8 + x, ty * 8 + y)
                       for x in range(8)] for y in range(8)]
                idx = add(px)
                if first is None:
                    first = idx
        shadow[name] = first
    shadow_count = len(tiles) - backdrop_count - logo_count

    out = pathlib.Path(__file__).resolve().parent.parent / "src" / "backdrop.h"
    lines = [
        "// Generated by tools/gen_backdrop.py, do not edit by hand.",
        "// V13 looks: backdrop map (BG_B 40x28), gold logo letters,",
        "// contact shadow sprites. Tiles load after the line pool.",
        f"#define BACKDROP_TILE_COUNT {len(tiles)}",
        f"// backdrop {backdrop_count}, logo {logo_count}, "
        f"shadow {shadow_count} tiles",
        "static const u32 backdrop_tiles[BACKDROP_TILE_COUNT * 8] = {",
    ]
    for t in tiles:
        lines.append("    " + ", ".join(f"0x{w:08x}" for w in t) + ",")
    lines.append("};")
    lines.append("static const u16 backdrop_map[40 * 28] = {")
    for r in range(H):
        lines.append("    " + ", ".join(str(v) for v in bmap[r * W:(r + 1) * W]) + ",")
    lines.append("};")
    lines.append("/* Logo letter tiles TL,TR,BL,BR per letter of SEGABASH. */")
    lines.append("static const u16 logo_letter_tiles[8][4] = {")
    for letter in LOGO:
        lines.append("    { " + ", ".join(str(v) for v in logo_tiles[letter]) + " },")
    lines.append("};")
    lines.append(f"#define SHADOW32_TILE {shadow['shadow32']}")
    lines.append(f"#define SHADOW16_TILE {shadow['shadow16']}")
    out.write_text("\n".join(lines) + "\n")
    print(f"backdrop tiles {len(tiles)} "
          f"(backdrop {backdrop_count}, logo {logo_count}, "
          f"shadow {shadow_count}) -> {out}")


if __name__ == "__main__":
    main()
