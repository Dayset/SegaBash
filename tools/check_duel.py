#!/usr/bin/env python3
"""Measure regular warrior sprite pressure on baked keys. Run from any cwd.

Host study only. Two players share a hidden selection slot and lake glint.
Each has a contact shadow. No props, hit markers or active selection rings.
Use --csv for the raw observations. All y rows count, including offscreen
ones, so clipping at the top and bottom cannot disguise a busy pose.
"""
import argparse
import csv
import re
import struct
from collections import defaultdict
from functools import lru_cache
from pathlib import Path
from statistics import mean

import gen_sphere as art

ROOT = Path(__file__).resolve().parents[1]
MAIN = (ROOT / "src/main.c").read_text()
SIN = list(map(int, re.findall(r"\d+", MAIN.split("sin_q[257] = {")[1].split("}")[0])))
SUN = int(re.search(r"^SUN_X,.*?= (\d+)", (ROOT / "tools/gen_backdrop.py").read_text(),
                    re.M).group(1))
VIEWS = [(0, 0), (960, 0), (768, 0), (64, 0), (64, 16)]
# Point order from physics.h, dimensions in quarter pixels from build_sat.
DIAM = [116, 40, 120, 75, 80] + [76, 60, 48, 64]*2 + [64, 56, 48, 60]*2
DRAW = [(i, i) for i in range(5)] + [(2, 3)]
for arm, leg in [(5, 13), (9, 17)]:
    DRAW += [(j, j) for start in (arm, leg) for j in range(start, start+4)]
    DRAW += [(j, j+1) for start in (arm, leg) for j in (start, start+1)]


def sine(a):
    i = a & 255
    return (SIN[i], SIN[256-i], -SIN[i], -SIN[256-i])[(a >> 8) & 3]


def keys():
    data = (ROOT / "src/attract_poses.h").read_text()
    pts = [tuple(map(int, q)) for q in re.findall(r"\{(-?\d+),(-?\d+),(-?\d+)\}", data)]
    assert len(pts) == 3*61*21 and len(DRAW) == 30 and len(SIN) == 257
    return [pts[i:i+21] for i in range(0, len(pts), 21)]


@lru_cache(None)
def shape(kind, size, variant=0):
    # Decode the game's actual column-major tile words to opaque row masks.
    if kind == "bone":
        words, w, h = art.capsule(*art.CAPSULES[size], abs(variant)*15)
    else:
        px = art.sphere_px(size) if kind == "ball" else art.eyes_px(size, variant)
        words = art.tiles_for(px, size, 0)
        w = h = art.container(size)//8
    masks = []
    dots = []
    for y in range(8*h):
        bits = 0
        for x in range(8*w):
            col = w*8-1-x if kind == "bone" and variant < 0 else x
            word = words[col//8*h*8+y]
            ink = (word >> (28-4*(col%8))) & 15
            if ink:
                dots.append((x, y, ink))
                bits |= 1 << x
        masks.append(bits)
    return w*8, tuple(masks), tuple(dots)


@lru_cache(None)
def dark(dots):
    return tuple((x, y, ink+7) for x, y, ink in dots)


def fighter(points, scale, view, order):
    yaw, pitch = view
    c, s = sine(yaw+256), sine(yaw)
    sc = (scale*11+5)//10
    depth = 20 + (24*pitch >> 4)
    ax, az = c*84*sc >> 14, s*84*sc >> 14
    yx, yz = -(s*depth*sc >> 14), c*depth*sc >> 14
    yy = -(88-(36*pitch >> 4))*sc
    xyz = [((x*ax+z*az)>>16, (x*yx+y*yy+z*yz)>>16, (z*c-x*s)>>14)
           for x, y, z in points]
    slots = {}

    def add(slot, z, x, y, image):
        width, rows, dots = image
        point = DRAW[slot][0] if slot < len(DRAW) else 0
        pal = 3 if point in (8, 12, 16, 20) else 2 if point == 4 or point >= 13 else 1
        if slot < len(DRAW) and DRAW[slot][0] == DRAW[slot][1] and z < -36:
            dots = dark(dots)
        slots[slot] = (z, x, y, width, rows, pal, dots)

    for slot, (a, b) in enumerate(DRAW):
        x, y, z = xyz[a]
        if a == b:
            if a == 1:
                z = min(z, xyz[0][2]-8)
            factor = min(282, max(230, 256+(z >> 3)))
            d = ((DIAM[a]*scale >> 6)*factor+2048) >> 12
            d = max(art.SIZES[0], min(art.SIZES[-1], d))
            off = d//2 + (art.container(d)-d)//2
            add(slot, z, x-off, y-off, shape("ball", d))
            if a == 0:
                head = d
            continue
        dx, dy = xyz[b][0]-x, xyz[b][1]-y
        major, minor = sorted((abs(dx), abs(dy)), reverse=True)
        length = major + (3*minor >> 3)
        if length < 5:
            continue
        group = sum(length >= v for v in (8, 11, 15, 20, 27))
        angle = sum(minor*100 >= major*v for v in (13, 41, 77))
        angle = angle if abs(dx) > abs(dy) else 6-angle
        image = shape("bone", group, -angle if (dx < 0) != (dy < 0) else angle)
        add(slot, min(z, xyz[b][2])-1, x+int(dx/2)-image[0]//2,
            y+int(dy/2)-len(image[1])//2, image)

    ux, uy, uz = (i-j for i, j in zip(points[2], points[4]))
    lx, ly, lz = (i-j for i, j in zip(points[9], points[5]))
    fx, fz = (uy*lz-uz*ly)>>6, (ux*ly-uy*lx)>>6
    if head >= 12 and (fz*c-fx*s)>>14 >= -20:
        screen = (fx*c+fz*s)>>14
        side = (screen > 70)-(screen < -70)
        size = art.DETAIL_SIZES[(head > 20)+(head > 28)]
        x, y, z = xyz[0]
        add(30, z+3, x-size//2, y-size//2, shape("eyes", size, side))
    # Match stable depth ties within a clip. The shadow stays independent.
    order.sort(key=lambda k: -slots[k][0] if k in slots else 32768)
    px, py, pz = points[4]
    width = 32 if py < 300 and scale >= 140 else 16
    shadow = ((px*yx+pz*yz >> 16)-width//4, width, width//2)
    return [slots[k] for k in order if k in slots], shadow


def pack_cells(cells):
    """Bound the cost of a software composite. Keep the original palettes.

    Greedily group adjacent occupied 8x8 cells into solid rectangles.
    No tile reuse or double buffering assumed. A tile containing two
    palettes is paid for twice. The source art remains resident.
    """
    # Form horizontal runs first. Only merge vertically when both
    # rows have the same span, so earlier rows cannot split a later run.
    pending = set(cells)
    spans = []
    for pal, y, x in sorted(cells):
        if (pal, y, x) not in pending:
            continue
        w = 1
        while w < 4 and (pal, y, x+w) in pending:
            w += 1
        for c in range(w):
            pending.remove((pal, y, x+c))
        spans.append((pal, y, x, w))
    rectangles = []
    runs = set(spans)
    for pal, y, x, w in spans:
        if (pal, y, x, w) not in runs:
            continue
        h = 0
        while h < 4 and (pal, y+h, x, w) in runs:
            runs.remove((pal, y+h, x, w))
            h += 1
        rectangles.append((pal, x, y, w, h))
    assert not runs and sum(w*h for _, _, _, w, h in rectangles) == len(cells)
    return rectangles


def encode(sprites, rects):
    """Return (palette, x, y, width, height, tile offset) and column-major 4bpp."""
    source = {}
    for _, x, y, _, _, pal, dots in sprites:
        for dx, dy, ink in dots:
            source.setdefault((x+dx, y+dy), (pal, ink))

    # A second palette may occupy the same cell. Emit only visible colors.
    data = bytearray()
    layout = []
    for pal, x, y, w, h in rects:
        layout.append((pal, x*8, y*8, w, h, len(data)//32))
        for tx in range(x, x+w):
            for ty in range(y, y+h):
                for j in range(ty*8, ty*8+8):
                    value = 0
                    for i in range(tx*8, tx*8+8):
                        bank, ink = source.get((i, j), (0, 0))
                        value = (value << 4) | (ink if bank == pal else 0)
                    data.extend(struct.pack(">I", value))

    decoded = {}
    for pal, x, y, w, h, offset in layout:
        for dy in range(h*8):
            for dx in range(w*8):
                tile = offset + (dx//8)*h + dy//8
                byte = data[32*tile + (dy%8)*4 + (dx%8)//2]
                ink = byte & 15 if dx & 1 else byte >> 4
                if ink:
                    assert (x+dx, y+dy) not in decoded
                    decoded[x+dx, y+dy] = pal, ink
    assert decoded == source
    return layout, data


def compact(sprites, shadow, verify=False, export=False):
    # The origin shift keeps integer bitset positions nonnegative.
    occupied = defaultdict(int)
    raw, kept, cropped = [shadow], [shadow], [shadow]
    cells = set()
    for _, x, y, width, rows, pal, _ in sprites:
        assert x >= -1024
        raw.append((y, width, len(rows)))
        visible = 0
        for j, mask in enumerate(rows, y):
            ink = mask & ~(occupied[j] >> (x+1024))
            visible |= ink
            while ink:
                cell = (x+(ink & -ink).bit_length()-1)//8
                cells.add((pal, j//8, cell))
                ink &= ~((1 << (8*(cell+1)-x))-1)
            occupied[j] |= mask << (x+1024)
        if visible:
            first = ((visible & -visible).bit_length()-1)//8
            last = (visible.bit_length()-1)//8
            kept.append(raw[-1])
            cropped.append((y, 8*(last-first+1), len(rows)))
    rects = pack_cells(cells)
    if export:
        return encode(sprites, rects)
    if verify:
        encode(sprites, rects)
    return raw, kept, cropped, [shadow]+[(y*8, w*8, h*8) for _, _, y, w, h in rects]


def budget(a, b, glint):
    events = defaultdict(lambda: [0, 0])
    for y, w, h in a+b+([(136-196, 32, 16)] if glint else []):
        events[y][0] += 1
        events[y][1] += w
        events[y+h][0] -= 1
        events[y+h][1] -= w
    n = pixels = 0
    count = width = 0
    for y in sorted(events):
        n += events[y][0]
        pixels += events[y][1]
        count = max(count, n)
        width = max(width, pixels)
    total = len(a)+len(b)+1+int(glint)
    return total, count, width, int(total > 80 or count > 20 or width > 320)


def run():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--csv", type=Path)
    parser.add_argument("--scale", type=int, action="append", help="fixed Q8 zoom, repeatable")
    parser.add_argument("--verify", action="store_true",
                        help="encode and decode each packed body and compare indexed pixels")
    args = parser.parse_args()
    poses = keys()
    records = []
    for scale in args.scale or (256, 192, 160, 128):
        for yaw, pitch in VIEWS:
            glint = ((SUN+16+960-yaw) & 1023)-32 < 320
            samples = []
            for i, pose in enumerate(poses):
                if i % 61 == 0:
                    order = list(range(31))
                samples.append(compact(*fighter(pose, scale, (yaw, pitch), order), verify=args.verify))
            for i, sample in enumerate(samples):
                for mode, other in (("solo", None), ("mirror", i),
                                    ("offset", (i+74) % len(poses))):
                    for k, stage in enumerate(("raw", "hidden", "trim", "pack")):
                        b = [] if other is None else samples[other][k]
                        records.append((scale, yaw, pitch, i, other, mode, stage,
                                        *budget(sample[k], b, glint),
                                        sum(w*h//64 for _, w, h in sample[k][1:]+b[1:])
                                        if stage == "pack" else 0))
    if args.csv:
        with args.csv.open("w", newline="") as f:
            w = csv.writer(f)
            w.writerow("scale yaw pitch key other mode stage entries peak width overflow extra_tiles".split())
            w.writerows(records)
    # With a common ground origin and no cross-player culling, every
    # additive limit is bounded by doubling the larger body on that row.
    # Mirrored pairs therefore give the exact worst case over all key pairs.
    print("scale mode stage frames entries avg peak width overflow extra_tiles")
    groups = defaultdict(list)
    for scale, _, _, _, _, mode, stage, *metrics in records:
        groups[scale, mode, stage].append(metrics)
    for key, data in groups.items():
        entries, peaks, widths, failures, tiles = zip(*data)
        print(*key, len(data), f"{min(entries)}..{max(entries)}",
              round(mean(entries), 2), max(peaks), max(widths), sum(failures), max(tiles))


if __name__ == "__main__":
    run()
