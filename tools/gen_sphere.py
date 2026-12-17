#!/usr/bin/env python3
"""Generate shaded sphere sprite tiles, head variant, and marker rings.

V5 fine sizes: balls at every 1 px diameter step, 5..32 px, normal
and dark. The old set (8/12/16/24/32) jumped 33 to 50 percent when
rotation or zoom crossed a threshold. 1 px steps cap the jump at
20 percent for the smallest 5 px ball, 12.5 percent at 8 px, and
about 3 percent at 31 px.

Range justification, from desired diameter in main.c (base diameter
times zoom 0.50..1.25 times depth factor 0.90..1.10): small balls
(base 12) want 5..17 px, limb balls (base 16) 7..22, torso (base
24) 11..32, head (base 32) 14..32. So spheres cover 5..32 and the
headband head covers 12..32 with margin. Rings are even diameters
10..32, selected ball diameter plus about 6 px, clamped.

Output: src/sphere_tiles.h, one tile blob plus lookup arrays indexed
by diameter. Palette indices 1..7 dark to bright; dark variant uses
8..14, which each fighter palette fills with a dimmer ramp of the
same hue, so far side balls read darker without spending another
palette. One tile set serves every ball color via palette. Dark
needs separate tiles because the palette index offset is baked into
the tile data; there is no spare palette for a dark red and a dark
blue, palettes are background, red, blue, ring.

Hardware sprite containers round up to 8 px: diameter 5..8 in an
8x8 sprite (1 tile), 9..16 in 16x16 (4 tiles), 17..24 in 24x24
(9 tiles), 25..32 in 32x32 (16 tiles). The ball is centered in its
container with pad = (container - diameter) // 2, and main.c
positions the sprite so growth alternates sides by 1 px instead of
jumping. VRAM cost is printed by this script and recorded in
docs/spike.md.
"""
import math
import pathlib

SIZES = list(range(5, 33))        # ball diameters, 1 px steps
HEAD_SIZES = list(range(12, 33))  # headband head diameters
RING_SIZES = list(range(10, 33, 2))  # selection ring diameters
DETAIL_SIZES = [16, 24, 32]  # v8 detail overlays, coarse is fine
# v8 detail from the 202 free tiles: eyes (3 facing offsets),
# belt stripe. 29 tiles per set of 16/24/32 containers,
# 4 sets = 116 tiles, 86 free after. Chest emblem was cut:
# invisible in screenshots and pushed scanline worst to 20/20. Cuff and shoe
# rings reuse ring tiles, no new tiles.
# light direction, upper left, toward viewer
LX, LY, LZ = -0.45, -0.55, 0.70
_norm = math.sqrt(LX * LX + LY * LY + LZ * LZ)
LX, LY, LZ = LX / _norm, LY / _norm, LZ / _norm


def container(size):
    """Hardware sprite container edge for a ball diameter."""
    if size <= 8:
        return 8
    if size <= 16:
        return 16
    if size <= 24:
        return 24
    return 32


# V15 shading (Dayset: warrior looked bad). Index 1 is a dark
# outline so overlapping balls separate, 2..6 a lit diffuse ramp
# with 2x2 ordered dither between steps (hides banding, the
# composite blur blends it), 7 a specular highlight. Lambert plus
# ambient plus Blinn specular, light upper left toward viewer.
HX, HY, HZ = LX, LY, LZ + 1.0
_hn = math.sqrt(HX * HX + HY * HY + HZ * HZ)
HX, HY, HZ = HX / _hn, HY / _hn, HZ / _hn
BAYER = ((0.25, 0.75), (1.0, 0.5))


def shade(x, y, size):
    r = size / 2.0
    c = (size - 1) / 2.0
    dx = (x - c) / r
    dy = (y - c) / r
    d2 = dx * dx + dy * dy
    if d2 > 1.0:
        return 0
    # 1 px dark rim (0.7 px on tiny balls so they keep a lit core)
    if math.sqrt(d2) > 1.0 - (1.0 if size >= 9 else 0.7) / r:
        return 1
    dz = math.sqrt(1.0 - d2)
    diff = max(0.0, dx * LX + dy * LY + dz * LZ)
    spec = max(0.0, dx * HX + dy * HY + dz * HZ) ** 40
    if spec > 0.5:
        return 7
    lum = 0.04 + 0.96 * diff
    v = 1.6 + lum * 4.9             # 2..6 continuous, dark terminator
    base = int(v)
    # dither only the middle of each step, solid bands between
    frac = min(1.0, max(0.0, (v - base - 0.5) * 2.2 + 0.5))
    if frac >= BAYER[y & 1][x & 1]:
        base += 1
    return max(2, min(6, base))


def sphere_px(size, headband=False):
    return [[shade(x, y, size) for x in range(size)] for y in range(size)]


def ring_px(size):
    """Transparent sprite, 2 px ring outline at the edge."""
    px = [[0] * size for _ in range(size)]
    c = (size - 1) / 2.0
    outer = size / 2.0 - 0.5
    for y in range(size):
        for x in range(size):
            d = math.hypot(x - c, y - c)
            if outer - 2.0 < d <= outer:
                px[y][x] = 7
    return px


def eyes_px(size, offset):
    """Two dark eyes below the headband, shifted by facing.
    offset -1, 0, +1: profile left, front, profile right.
    Palette index 7 is black in PAL0."""
    px = [[0] * size for _ in range(size)]
    c = (size - 1) / 2.0
    ex = c + offset * size * 0.20
    ey = size * 0.54
    gap = size * 0.17
    r = max(1.0, size / 11.0)
    for y in range(size):
        for x in range(size):
            if (math.hypot(x - (ex - gap), y - ey) <= r or
                    math.hypot(x - (ex + gap), y - ey) <= r):
                if shade(x, y, size):
                    px[y][x] = 7
    return px


def belt_px(size):
    """Horizontal belt stripe across the pelvis ball, index 7
    (yellow in PAL3)."""
    px = [[0] * size for _ in range(size)]
    for y in range(size):
        for x in range(size):
            v = shade(x, y, size)
            if v and size * 0.56 <= y < size * 0.72:
                px[y][x] = v   # shaded gold band in PAL3
    return px


def tiles_for(px, size, index_offset):
    """Tile words for a size x size image centered in its container."""
    sprite_size = container(size)
    pad = (sprite_size - size) // 2
    words = []
    n = sprite_size // 8
    # sprite tiles are column major
    for tx in range(n):
        for ty in range(n):
            for row in range(8):
                y = ty * 8 + row - pad
                w = 0
                for i in range(8):
                    x = tx * 8 + i - pad
                    v = px[y][x] if 0 <= x < size and 0 <= y < size else 0
                    if v:
                        v += index_offset
                    w = (w << 4) | v
                words.append(w)
    return words


def main():
    blob = []
    tables = {}

    def add_table(name, entries):
        """entries: list of (diameter, words). Records tile offsets."""
        offsets = []
        for _dia, words in entries:
            offsets.append(len(blob) // 8)
            blob.extend(words)
        tables[name] = offsets
        return sum(len(w) // 8 for _d, w in entries)

    counts = {}
    for dark in (0, 7):
        suffix = "_dark" if dark else ""
        counts["sphere" + suffix] = add_table(
            "sphere_tile" + suffix,
            [(s, tiles_for(sphere_px(s), s, dark)) for s in SIZES])
    counts["ring"] = add_table(
        "ring_tile", [(s, tiles_for(ring_px(s), s, 0)) for s in RING_SIZES])
    for off, name in ((-1, "eyes_l_tile"), (0, "eyes_c_tile"),
                      (1, "eyes_r_tile")):
        counts[name] = add_table(
            name, [(s, tiles_for(eyes_px(s, off), s, 0))
                   for s in DETAIL_SIZES])
    counts["belt"] = add_table(
        "belt_tile", [(s, tiles_for(belt_px(s), s, 0))
                      for s in DETAIL_SIZES])

    total_tiles = len(blob) // 8
    out = pathlib.Path(__file__).resolve().parent.parent / "src" / "sphere_tiles.h"
    lines = [
        "// Generated by tools/gen_sphere.py, do not edit by hand.",
        "// V5 fine sizes: balls 5..32 px in 1 px steps, headband head",
        "// 12..32 px, rings even 10..32 px. Normal indices 1..7, dark",
        "// variants 8..14, v8 detail eyes/belt 16/24/32. Lookup",
        "// arrays hold tile offsets into",
        "// sphere_tiles_all, indexed by diameter minus the minimum.",
        f"#define BALL_DIA_MIN {SIZES[0]}",
        f"#define BALL_DIA_MAX {SIZES[-1]}",
        f"#define HEAD_DIA_MIN {HEAD_SIZES[0]}",
        f"#define RING_DIA_MIN {RING_SIZES[0]}",
        f"#define SPHERE_TILE_COUNT {total_tiles}",
    ]
    for name, offsets in tables.items():
        lines.append(f"static const u16 {name}[{len(offsets)}] = {{")
        for i in range(0, len(offsets), 8):
            lines.append("    " + ", ".join(str(o) for o in offsets[i:i + 8]) + ",")
        lines.append("};")
    lines.append(f"static const u8 ball_container_px[{len(SIZES)}] = {{")
    cont = [container(s) for s in SIZES]
    for i in range(0, len(cont), 8):
        lines.append("    " + ", ".join(str(c) for c in cont[i:i + 8]) + ",")
    lines.append("};")
    lines.append(f"static const u32 sphere_tiles_all[{len(blob)}] = {{")
    for i in range(0, len(blob), 4):
        lines.append("    " + ", ".join(f"0x{w:08X}" for w in blob[i:i + 4]) + ",")
    lines.append("};")
    lines.append("")
    out.write_text("\n".join(lines))
    for name, n in counts.items():
        print(f"  {name}: {n} tiles ({n * 32} bytes)")
    print(f"wrote {out} ({total_tiles} tiles, {total_tiles * 32} bytes)")


if __name__ == "__main__":
    main()
