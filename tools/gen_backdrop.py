#!/usr/bin/env python3
"""Generate backdrop, logo and shadow tiles (src/backdrop.h).

Backdrop is the BG_B tilemap, the sunset arena. The far scenery (rows
0-13: night sky, pagoda, a sun with Elite's fuzzy edge, mountains) is a
ring of 128 columns, 1024 pixels for a full turn of the camera; main.c
slides it. The near scenery (rows 14-20: terrace, tree line, lake, edge of
the floor) slides less, 768, 512 or 256 pixels for a turn, and repeats
within that, so the 64 columns of the plane hold it all.
Below it stand the teal floor with the ring and dark panel rows for the
HUD, 40 columns. Hills, clouds and trees come back at whole tile
distances, so they need few tiles of their own.

All of it uses palette 0, which is changed three times on the way down
the screen (PALS, band_hint in src/main.c). The change may come a few
lines late, so the first 8 lines of a band only use colours that are the
same on both sides of it. Only entries 0-4 and 9-11 change; the others
serve props and text too (FIXED: 12 and 13 dark, 13 is the shadow).
Entries 2, 3, 10 and 11 reach the VDP as the next line starts and show as
a dot near its left edge, so they get colours close to that line's.

Sun: classic Elite draws it as horizontal lines and adds the same random
amount to both ends of a line, new on every redraw. Here SUN_FRAMES sets
of the tiles its edge crosses are made in advance. They are the last
SUN_TILE_COUNT backdrop tiles, and main.c sends another set to VRAM every
second frame.

Logo: SEGABASH in chunky 16x16 letters (8x8 font scaled 2x),
palette 3 gold ramp: 1 outline, 4/5 fill, 6 top light, 7 sparkle.
Unique letters only, S/E/G/A/B/H.

Shadow: flat ellipse sprites 32x16 and 16x8, palette 0 index 13.
"""
import math
import pathlib
import random

W, H = 40, 28
RING, FAR, NEAR = 1024, 14, 21      # pixels round, rows above the floor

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


# Bands start at these lines. RGB 0-7 per entry.
BAND_Y = (0, 56, 112, 152)
FIXED = {5: 0o555, 6: 0o223, 7: 0o751, 8: 0o000, 12: 0o102, 13: 0o101,
         14: 0o477, 15: 0o777}
PALS = [
    # night sky; 10 is shared with the next band, 11 cloud
    {0: 0o002, 1: 0o003, 2: 0o103, 3: 0o104, 4: 0o114, 9: 0o214, 10: 0o313,
     11: 0o335},
    # sunset: 3, 2, 11, 1, 4, 9 downwards, 0 lower sun
    {0: 0o757, 1: 0o634, 2: 0o524, 3: 0o424, 4: 0o644, 9: 0o764, 10: 0o313,
     11: 0o534},
    # hills and lake
    {0: 0o234, 1: 0o755, 2: 0o123, 3: 0o112, 4: 0o334, 9: 0o764, 10: 0o113,
     11: 0o224},
    # floor: 1, 11, 10, 3, 2 towards the viewer, 4 grid, 9 ring; 0 is also
    # the border under the picture on a TV
    {0: 0o102, 1: 0o054, 2: 0o032, 3: 0o033, 4: 0o055, 9: 0o365, 10: 0o043,
     11: 0o044},
]

SUN_X, SUN_Y, SUN_R, SUN_BOTTOM = 252, 86, 26, 112
SUN_FRINGE = 3          # Elite: 1 at this radius, 3 from radius 40
SUN_FRAMES = 8

# Steps of the sky and the floor: line, colour. In the four lines before
# a step the two colours are mixed.
SKY = ((0, 0), (16, 1), (24, 2), (30, 3), (36, 4), (42, 9), (48, 10),
       (66, 3), (74, 2), (82, 11), (90, 1), (98, 4), (108, 9), (112, 9))
FLOOR = ((160, 1), (170, 11), (178, 10), (186, 3), (194, 2))

STARS = ((50, 6), (98, 6), (186, 6), (133, 10), (301, 10), (37, 10),
         (229, 13), (186, 14), (141, 18), (18, 22), (269, 18), (106, 22),
         (45, 21), (237, 21), (101, 29), (205, 29), (157, 34), (221, 34),
         (301, 34), (85, 34), (277, 34))
SPARKLES = ((51, 11), (195, 27), (163, 35), (235, 19))
# Clouds: line, first pixel, length. Whole tiles, so tiles repeat.
CLOUDS = ((28, 40, 8), (30, 24, 16), (30, 48, 32), (31, 56, 24),
          (32, 56, 24), (33, 48, 16), (36, 56, 24), (39, 16, 40),
          (43, 256, 24), (44, 264, 40), (45, 32, 32), (45, 144, 32),
          (46, 152, 32), (66, 264, 40), (68, 112, 24), (68, 296, 24),
          (70, 272, 24), (71, 104, 24), (71, 144, 24), (73, 160, 24),
          (78, 176, 16), (78, 216, 16), (80, 176, 24), (82, 184, 24))

# Pagoda centred on x 38: line -> half widths; windows punched out.
def pagoda(x, y):
    if y >= 111 or y < 59:
        return None
    d = abs(2 * x - 75) // 2        # 0 at the two centre columns
    if y < 74:
        return 12 if d == 0 or (y == 66 and d < 5) else None
    for top, body, wide in ((74, 11, 17), (84, 13, 22), (94, 16, 28)):
        if top <= y < top + 4 + (top > 74):     # upturned roof
            r = y - top
            if d <= wide and (d >= wide - 2 - 2 * r or r > 2 or d < body):
                return 12
        elif top + 4 <= y < top + 10 or (top == 94 and y >= 98):
            r = y - top - 4 - (top > 74)
            if d <= max(body, wide - 3 * r - 3):
                r = y - (79 if top == 74 else 90 if top == 84 else 102)
                if 0 <= r < 4 and d < body - 1 and (d + 1) % 5 in (0, 1):
                    return 2
                return 12
    return None


def ridge(x, points):
    """Height of a jagged ridge at x, from (x, y) corners."""
    for (x0, y0), (x1, y1) in zip(points, points[1:]):
        if x0 <= x <= x1:
            return y0 + (y1 - y0) * (x - x0) // (x1 - x0) + (x * 3 % 8) // 3
    return 999


def trees(x):
    """Tree line, repeating every 64 pixels: distance of its top from
    line 120."""
    return min(tip + 2 * abs(x % 64 - at) - (abs(x % 64 - at) % 3 == 0)
               for at, tip in ((5, 7), (13, 1), (22, 8), (31, 4), (42, 9),
                               (53, 3)))


# Ridges from (x, y) corners, and where each one starts on the ring, near
# ones first. Slopes of 1 and 1/2 on whole tiles, so that they share tiles.
HILL = ((-16, 112), (48, 80), (80, 112))
RANGE = ((0, 112), (32, 96), (48, 104), (64, 96), (96, 112))
PEAK = ((0, 112), (48, 88), (72, 112))
SCENE = ((HILL, 10, (0, 472, 832)), (RANGE, 3, (72, 384, 544, 904)),
         (PEAK, 10, (264, 704)))
OPEN = (96, 352)            # open water between the trees, 160 wide


def sun_half(y):
    d = y + 0.5 - SUN_Y
    return math.sqrt(max(0, SUN_R * SUN_R - d * d)) if \
        SUN_Y - SUN_R <= y < SUN_BOTTOM else 0


def ramp(steps, x, y):
    for (y0, c0), (y1, c1) in zip(steps, steps[1:]):
        if y < y1:
            return c1 if y >= y1 - 4 and (x + y) & 1 else c0
    return steps[-1][1]


def backdrop_px(x, y, fringe):
    """Palette 0 index for backdrop pixel x,y (320x224). fringe is what
    the random edge adds to the sun on this line."""
    if y >= 160:
        return floor_px(x, y)
    p = x % 64
    shore = next((a for a in OPEN if a <= x < a + 160), None)
    if y < 112:
        c = pagoda(x, y)
        if c is not None:
            return c
        for shape, colour, starts in SCENE:
            for a in starts:
                k = (x - a + 512) % RING - 512
                if y < ridge(k, shape):
                    continue
                if shape is PEAK:
                    if abs(k - 44) < 16 and y < ridge(k, shape) + 9 \
                            - abs(48 - k) // 2 and (k + y // 2) % 7 < 4:
                        return 9        # last light on the peak
                return colour
        k = (x % 320 + x // 320 * 136) % 320
        for cy, cx, n in CLOUDS:
            if y == cy and cx <= k < cx + n:
                return 11 if y < 56 else 9
        if (k, y) in STARS:
            return 5
        for sx, sy in SPARKLES:
            if abs(k - sx) + abs(y - sy) < 2:
                return 15 if (k, y) == (sx, sy) else 11
        half = sun_half(y)
        if half and abs(x + 0.5 - SUN_X) < half + fringe:
            if y in (92, 93, 99, 100, 101, 107, 108, 109):
                return 4            # bars of the setting sun
            return ramp(((0, 15), (84, 0), (104, 9)), x, y)
        return ramp(SKY, x, y)
    if y < 120:                     # terrace edge with lights
        return 7 if y == 114 and x % 16 < 2 else 13 if y < 116 else 12
    if y < 139:
        if shore is None and y >= 120 + trees(p):
            return 12
        # Two hills over open water, flat behind the trees.
        far = 126 - 5 * math.sin((x - shore) % 80 / 80 * math.pi) \
            if shore is not None else 126
        if y >= far + 5:
            return 3
        if y >= far:
            return 2
        return ramp(((0, 0), (126, 11)), x, y)
    if y < 152:                     # lake
        k = (p // 4 * 7 + y * 13 + (p // 16) * (y % 5)) % 23
        base = (6, 0, 6, 11)[y % 4]
        return 4 if k == 1 else 3 if k == 2 else 10 if k == 3 else base
    return 12


def glint_px(x, y):
    """The light of the sun on the lake, a 32x16 sprite from line 136."""
    y += 136
    k = (x // 4 * 7 + y * 13 + (x // 16) * (y % 5)) % 23
    if y >= 139 and abs(x - 16) < 4 + (y * 5 % 7) + (y - 139) // 2 \
            and k % 3 == 0:
        return 9 if y & 1 else 1
    return 0


def floor_px(x, y):
    if y >= 200:                    # HUD panel
        return 12
    if y in (162, 163):             # edge lights
        return 9 if x // 8 % 4 else 15
    dx = (x - 159.5) / 118
    dy = (y - 184) / 16
    d = dx * dx + dy * dy
    if 0.88 < d < 1.0:
        return 9
    if y in (161, 170, 183):
        return 4
    return ramp(FLOOR, x, y)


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
    return 13 if d < 0.55 or (x + y) & 1 else 0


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

    def cell(tx, ty, fringe):
        return [[backdrop_px(tx * 8 + x, ty * 8 + y, fringe[ty * 8 + y])
                 for x in range(8)] for y in range(8)]

    # Every line of the sun gets another fringe in every frame.
    rng = random.Random(1984)
    fringes = [[0] * (H * 8)] + [
        [rng.randint(0, SUN_FRINGE) for _ in range(H * 8)]
        for _ in range(SUN_FRAMES)]

    # Backdrop map: still cells first, then the cells the fuzz changes.
    bmap = {}
    edge = []
    for ty in range(H):
        for tx in range(RING // 8 if ty < FAR else 64 if ty < NEAR else W):
            looks = [cell(tx, ty, f) for f in fringes] \
                if BAND_Y[1] <= ty * 8 < BAND_Y[2] and 26 <= tx < 38 else \
                [cell(tx, ty, fringes[0])]
            if any(px != looks[0] for px in looks):
                edge.append(((ty, tx), looks[1:]))
            else:
                bmap[ty, tx] = add(looks[0])
    sun_first = len(tiles)
    for k, (at, looks) in enumerate(edge):
        bmap[at] = sun_first + k
        tiles.append(tile_words(looks[0]))
    sun_frames = [tile_words(looks[f]) for f in range(SUN_FRAMES)
                  for _, looks in edge]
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
    glint = len(tiles)
    tiles += [tile_words([[glint_px(tx * 8 + x, ty * 8 + y) for x in range(8)]
                          for y in range(8)])
              for tx in range(4) for ty in range(2)]
    shadow_count = len(tiles) - backdrop_count - logo_count

    out = pathlib.Path(__file__).resolve().parent.parent / "src" / "backdrop.h"
    lines = [
        "// Generated by tools/gen_backdrop.py, do not edit by hand.",
        "// Backdrop map (BG_B 40x28), gold logo letters, contact shadow",
        "// sprites, sun edge frames and the palette 0 of each band.",
        f"#define BACKDROP_TILE_COUNT {len(tiles)}",
        f"#define PICTURE_TILE_COUNT {backdrop_count}",
        f"// backdrop {backdrop_count}, logo {logo_count}, "
        f"shadow {shadow_count} tiles",
        "static const u32 backdrop_tiles[BACKDROP_TILE_COUNT * 8] = {",
    ]
    for t in tiles:
        lines.append("    " + ", ".join(f"0x{w:08x}" for w in t) + ",")
    lines.append("};")
    lines.append("/* Tilemap words: far scenery by columns, the rest by rows. */")
    lines.append("#define T(k) BACKDROP_VRAM(k)")
    lines.append(f"#define FAR_ROWS {FAR}\n#define NEAR_ROWS {NEAR - FAR}")
    lines.append(f"static const u16 scenery_map[{RING // 8}][FAR_ROWS] = {{")
    for c in range(RING // 8):
        lines.append("    { " + ", ".join(
            f"T({bmap[r, c]})" for r in range(FAR)) + " },")
    lines.append("};")
    lines.append(f"static const u16 near_map[{H - FAR}][64] = {{")
    for r in range(FAR, H):
        lines.append("    { " + ", ".join(
            f"T({bmap[r, c]})" for c in range(64) if (r, c) in bmap) + " },")
    lines.append("};")
    lines.append("#undef T")
    lines.append("/* Logo letter tiles TL,TR,BL,BR per letter of SEGABASH. */")
    lines.append("static const u16 logo_letter_tiles[8][4] = {")
    for letter in LOGO:
        lines.append("    { " + ", ".join(str(v) for v in logo_tiles[letter]) + " },")
    lines.append("};")
    lines.append(f"#define SUN_FIRST {sun_first}")
    lines.append(f"#define SUN_TILE_COUNT {len(edge)}")
    lines.append(f"#define SUN_FRAMES {SUN_FRAMES}")
    lines.append("static const u32 sun_frames[SUN_FRAMES * SUN_TILE_COUNT * 8] = {")
    for t in sun_frames:
        lines.append("    " + ", ".join(f"0x{w:08x}" for w in t) + ",")
    lines.append("};")
    lines.append("/* Read by the band_hint code, so kept out of LTO renaming. */")
    lines.append("__attribute__((used, externally_visible))")
    lines.append("const u16 band_pal[4][16] = {")
    for pal in PALS:
        rgb = [{**FIXED, **pal}[i] for i in range(16)]
        lines.append("    { " + ", ".join(
            f"0x{(c & 7) << 9 | (c >> 3 & 7) << 5 | (c >> 6) << 1:04x}"
            for c in rgb) + " },")
    lines.append("};")
    lines.append(f"#define SHADOW32_TILE {shadow['shadow32']}")
    lines.append(f"#define SHADOW16_TILE {shadow['shadow16']}")
    lines.append(f"#define GLINT_TILE {glint}\n#define SUN_X {SUN_X}")
    out.write_text("\n".join(lines) + "\n")
    print(f"backdrop tiles {len(tiles)} "
          f"(backdrop {backdrop_count}, logo {logo_count}, "
          f"shadow {shadow_count}) -> {out}")


if __name__ == "__main__":
    main()
