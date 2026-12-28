#!/usr/bin/env python3
"""Check sprite size steps and Genesis tile usage, and compare proportions.

The reference is a roughly 198 px tall T-pose. Its lengths are estimates
from the supplied image. Compare fractions of standing height at neutral
zoom/depth, independent of the different arm poses and camera angles.
"""
from pathlib import Path
import re

from gen_sphere import CAPSULES, DETAIL_SIZES, RING_SIZES, SIZES, capsule, container

SRC = Path(__file__).resolve().parents[1] / "src"
MAIN = (SRC / "main.c").read_text()
# Draw definitions use half-pixel units. Use quarter pixels like desired_dia.
BASES = {name: int(size) * 2 for name, size in
         re.findall(r"J\(SB_(?:##side##_)?(\w+), (\d+),", MAIN)}
BASES["LUMBAR"] = BASES["LUMBAR"] * 3 // 4


def desired(base, scale, factor):
    dia = (((base * scale) >> 6) * factor + 2048) >> 12
    return max(min(SIZES), min(max(SIZES), dia))


def size_steps():
    # Manual zoom reaches scale 64. Below 5 px a 1 px step is
    # over 21% by arithmetic, so the relative bound applies from
    # 5 px up and the absolute step is checked everywhere.
    worst = 0
    for base in sorted(set(BASES.values())):
        for factor in range(230, 283):
            prev = desired(base, 64, factor)
            for scale in range(65, 331):
                curr = desired(base, scale, factor)
                if curr - prev > 1:
                    raise SystemExit("Diameter jumps over 1 px")
                if prev >= 5:
                    worst = max(worst, curr / prev - 1)
                if factor > 230 and desired(base, scale, factor-1) >= 5:
                    worst = max(worst, curr / desired(base, scale, factor-1) - 1)
                prev = curr
    print(f"Maximum diameter step from 5 px in zoom/depth sweep {100 * worst:.1f}%")
    if worst > .21:
        raise SystemExit("Diameter step exceeds 21%")


def proportions():
    # The first baked guard includes all 21 Q8 landmarks in physics.h order.
    guard = next(line for line in (SRC / "attract_poses.h").read_text().splitlines()
                 if "{{{" in line)
    points = [tuple(map(int, xyz)) for xyz in
              re.findall(r"\{(-?\d+),(-?\d+),(-?\d+)\}", guard)]
    if len(points) != 21:
        raise SystemExit("Expected 21 guard landmarks")

    def compare(label, spacing, head, shoulder, knee, shin, foot):
        sx, sy = 84 * spacing / 256, 88 * spacing / 256
        height = (points[0][1] - points[16][1]) * sy + (head + foot) / 2
        measures = [
            ("head diameter", head, 34),
            ("shoulder diameter", shoulder, 22),
            ("knee diameter", knee, 15),
            ("shin width", shin, 16),
            ("shoulder span", (points[9][2] - points[5][2]) * sx, 51),
            ("hip span", (points[17][2] - points[13][2]) * sx, 30),
        ]
        print(f"{label}   estimated standing height {height:.1f}px")
        error = 0
        for name, width, ref in measures:
            game, image = 100 * width / height, 100 * ref / 198
            print(f"  {name:20s} {game:5.1f}%   reference {image:5.1f}%")
            error += abs(game - image)
        print(f"  Mean absolute difference {error / len(measures):.2f} percentage points")

    # Original 380a973 draw definitions, using the round shin midpoint.
    compare("Original", 1, 23, 17, 16, 17, 15)
    diam = {k: desired(v, 256, 256) for k, v in BASES.items()}
    spacing = (256 * 11 + 5) // 10
    compare("Capsules", spacing / 256, diam["HEAD"], diam["SHOULDER"],
            diam["KNEE"], CAPSULES[-1][1], diam["FOOT"])


def definition(text, name):
    return int(re.search(rf"^#define {name}\s+(\d+)", text, re.M)[1])


def tiles(sizes):
    return sum((container(d) // 8) ** 2 for d in sizes)


def tile_budget():
    bones = 0
    for length, width in CAPSULES:
        for angle in range(0, 91, 15):
            words, w, h = capsule(length, width, angle)
            if not (1 <= w <= 4 and 1 <= h <= 4 and len(words) == w * h * 8):
                raise SystemExit("Invalid capsule dimensions")
            bones += w * h
    # Normal, dark and football sets, selection rings and three visor angles.
    total = 3 * tiles(SIZES) + tiles(RING_SIZES) + 3 * tiles(DETAIL_SIZES) + bones
    header = (SRC / "sphere_tiles.h").read_text()
    if total != definition(header, "SPHERE_TILE_COUNT"):
        raise SystemExit("Stale sprite header. Run tools/gen_sphere.py")
    lines = definition(MAIN, "LINE_POOL")
    picture = (SRC / "backdrop.h").read_text()
    backdrop = definition(picture, "BACKDROP_TILE_COUNT")
    shadow = backdrop - definition(picture, "SHADOW32_TILE")
    marker = definition(MAIN, "MARKER_TILE_COUNT")
    floor = definition(MAIN, "FLOOR_TILE_COUNT")
    # Picture and logo: up to the font, then the unused window plane.
    low = 0xC000 // 32 - 96 - (16 + total + lines)
    high = 0x1000 // 32 - (backdrop - shadow - low)
    end = (0x10000 - 0xF680) // 32 - floor - marker - shadow
    print(f"{total} sprite tiles including {bones} capsule tiles, {lines} dynamic, {floor} floor and rope, "
          f"{backdrop} backdrop, {marker} marker. {high} tiles free in the window plane, "
          f"{end} after the sprite table.")
    # The edge of the sun goes out in one transfer, so it is in one piece.
    if min(low, high, end) < 0 or definition(picture, "SUN_FIRST") < low:
        raise SystemExit("Artwork overlaps the font, the maps or the sprite table")


if __name__ == "__main__":
    size_steps()
    proportions()
    tile_budget()
    print("PASS")
