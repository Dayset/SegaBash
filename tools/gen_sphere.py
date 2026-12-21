#!/usr/bin/env python3
"""Bake sphere, visor, selection and capsule sprites into Genesis tiles.

Capsules use the nearest of seven 15-degree angles plus horizontal
reflection. Rectangular containers limit transparent scanline width.
"""
import math
import pathlib

SIZES = list(range(3, 33))        # ball diameters, 1 px steps; 3-4 keep wide zoom proportions
DETAIL_SIZES = [16, 24, 32]
RING_SIZES = list(range(10, 33, 2))
CAPSULES = ((6, 3), (9, 4), (12, 6), (16, 8), (24, 11), (32, 14))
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


# Index 1 is a dark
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


def sphere_px(size):
    return [[shade(x, y, size) for x in range(size)] for y in range(size)]


def football_px(size):
    """White panels with dark pentagons in the ceramic palette."""
    pixels = sphere_px(size)
    for y, row in enumerate(pixels):
        for x, ink in enumerate(row):
            if ink <= 1:
                continue
            u, v = (x + .5)/size - .5, (y + .5)/size - .5
            r, theta = math.hypot(u, v), math.atan2(v, u) + math.pi/2
            sector = math.remainder(theta, math.tau/5)
            central = r*math.cos(sector) < .135
            edge = r*math.cos(sector) > .32 + .55*r*abs(math.sin(sector))
            row[x] = 8 if central or edge else min(7, ink + 1)
    return pixels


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
    """Black visor with twin crimson slits. PAL1 uses black at index 8."""
    px = [[0] * size for _ in range(size)]
    c = (size - 1) / 2
    for y in range(size):
        for x in range(size):
            u = (x - c) / size - 0.20 * offset
            v = (y - c) / size
            if abs(u) < .36 and -.13 < v < .14 and math.hypot(x-c, y-c) < .43*size:
                px[y][x] = 8
                if .035 < abs(u) < .28 and abs(v+.31*abs(u)-.08) < .047:
                    px[y][x] = 6
    return px


def capsule(length, width, angle):
    """Shade a cylinder with rounded ends using distance to its centreline."""
    dx, dy = math.cos(math.radians(angle)), math.sin(math.radians(angle))
    half = (length - width) / 2
    w = math.ceil((2*half*dx + width - .001) / 8)
    h = math.ceil((2*half*dy + width - .001) / 8)
    words = []
    for tx in range(w):
        for ty in range(h):
            for row in range(8):
                word = 0
                for col in range(8):
                    x, y = 8*tx + col + .5 - 4*w, 8*ty + row + .5 - 4*h
                    t = max(-half, min(half, x*dx + y*dy))
                    u, v = 2*(x-t*dx)/width, 2*(y-t*dy)/width
                    r = u*u + v*v
                    ink = 0
                    if r < 1:
                        light = LX*u + LY*v + LZ*math.sqrt(1-r)
                        ink = 1 if r > .82 else max(2, min(7, round(3 + light*4)))
                    word = (word << 4) | ink
                words.append(word)
    return words, w, h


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
    dimensions = []
    entries = []
    for length, width in CAPSULES:
        for angle in range(0, 91, 15):
            words, w, h = capsule(length, width, angle)
            entries.append((length, words))
            dimensions.append((w, h))
    counts["capsules"] = add_table("capsule_tile", entries)

    counts["football"] = add_table(
        "football_tile", [(s, tiles_for(football_px(s), s, 0)) for s in SIZES])
    total_tiles = len(blob) // 8
    out = pathlib.Path(__file__).resolve().parent.parent / "src" / "sphere_tiles.h"
    lines = [
        "// Generated by tools/gen_sphere.py, do not edit by hand.",
        "// Normal and dark spheres, selection rings, visors, capsule limbs and footballs.",
        f"#define BALL_DIA_MIN {SIZES[0]}",
        f"#define BALL_DIA_MAX {SIZES[-1]}",
        f"#define RING_DIA_MIN {RING_SIZES[0]}",
        f"#define SPHERE_TILE_COUNT {total_tiles}",
    ]
    for axis, name in enumerate(("capsule_w", "capsule_h")):
        lines.append(f"static const u8 {name}[] = {{" +
                     ", ".join(str(d[axis]) for d in dimensions) + "};")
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
