#!/usr/bin/env python3
"""Bake the CPU fighter's body parts for src/duel_draw.h.

He is drawn in software into one 15 colour picture, so that he takes 1 to 4
sprites on a line instead of up to 20. Every part exists shifted by 0 to 7
pixels and in both of his colours. Output, big endian:

  u32 offset of each image: ball[hue][diameter][shift],
      capsule[hue][shape][mirrored][shift], visor[facing][size][shift]
  image: s16 columns, then per 8 pixel column s16 first row, s16 rows and
      rows times (u32 mask of what stays, u32 new pixels)
"""
import struct
from pathlib import Path

import gen_sphere as art

ROOT = Path(__file__).resolve().parents[1]
BALLS = range(3, 25)
VISORS = (16, 24)
GREEN, GOLD = 7, 0      # added to inks 1 to 7 of palette 3


def image(rows, shift):
    """rows: lists of inks, 0 is clear."""
    wide = (max(map(len, rows)) + shift + 7)//8
    out = [struct.pack(">h", wide)]
    for col in range(wide):
        lines = []
        for y, row in enumerate(rows):
            mask = ink = 0
            for i in range(8):
                x = 8*col + i - shift
                v = row[x] if 0 <= x < len(row) else 0
                mask = mask << 4 | (0 if v else 15)
                ink = ink << 4 | v
            lines.append((mask, ink))
        used = [y for y, (m, _) in enumerate(lines) if m != 0xFFFFFFFF]
        first, last = (used[0], used[-1]+1) if used else (0, 0)
        out.append(struct.pack(">hh", first, last-first))
        out += [struct.pack(">II", *lines[y]) for y in range(first, last)]
    return b"".join(out)


def dyed(rows, hue):
    return [[v + hue if v else 0 for v in row] for row in rows]


def capsule(length, width, angle):
    words, w, h = art.capsule(length, width, angle)
    return [[words[x//8*h*8 + y] >> (28 - 4*(x % 8)) & 15 for x in range(8*w)]
            for y in range(8*h)]


def main():
    images = []
    for hue in (GREEN, GOLD):
        images += [image(dyed(art.sphere_px(d), hue), s) for d in BALLS for s in range(8)]
    for hue in (GREEN, GOLD):
        for length, width in art.CAPSULES:
            for angle in range(0, 91, 15):
                rows = dyed(capsule(length, width, angle), hue)
                for part in (rows, [r[::-1] for r in rows]):
                    images += [image(part, s) for s in range(8)]
    for off in (-1, 0, 1):
        for size in VISORS:
            images += [image(art.eyes_px(size, off), s) for s in range(8)]
    at = 4*len(images)
    table = []
    for data in images:
        table.append(at)
        at += len(data)
    blob = struct.pack(f">{len(table)}I", *table) + b"".join(images)
    (ROOT/"src/bot_art.bin").write_bytes(blob)
    print(f"bot_art.bin: {len(images)} images, {len(blob)} bytes")


if __name__ == "__main__":
    main()
