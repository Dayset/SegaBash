#!/usr/bin/env python3
"""Verify fine ball size smoothness and VRAM budget, host side.

Mirrors desired_dia in src/main.c: base diameter times camera zoom
(8.8, 128..320) times depth factor (8.8, clamped 230..282), rounded
to nearest px, clamped 5..32. Sweeps zoom and depth and lists the
size sequence each ball role passes through, so the maximum size
step is a measured number, not a claim. Also recomputes the VRAM
tile budget from the container rounding rule.
"""
import sys

OLD = [8, 12, 16, 24, 32]
# Base diameters in half px, mirroring draw_defs in src/main.c.
# V6 proportions: shoulder 19 px (+20%), elbow/knee/foot 14.5 px
# (-10%), hand 17 px (+5%), mid-limb fill unchanged at 12 px.
BASES = {"small (neck, ankle, mid)": 24,
         "elbow/knee/foot 14.5px": 29, "limb joint (hip)": 32,
         "hand 17px": 34, "shoulder 19px": 38,
         "torso (chest, pelvis)": 48, "head": 64}


def desired(base, scale, factor):
    # base in half px, mirrors desired_dia in src/main.c
    dia = (((base * scale) >> 5) * factor + 2048) >> 12
    return max(5, min(32, dia))


def sequence(values):
    out = []
    for v in values:
        if not out or out[-1] != v:
            out.append(v)
    return out


def container(dia):
    return 8 if dia <= 8 else 16 if dia <= 16 else 24 if dia <= 24 else 32


def tiles(sizes):
    return sum((container(d) // 8) ** 2 for d in sizes)


def main():
    print("old size steps:", ", ".join(
        f"{a}->{b} +{(b / a - 1) * 100:.0f}%"
        for a, b in zip(OLD, OLD[1:])))
    print("new size steps: 1 px everywhere, worst 5->6 +20%, "
          "8->9 +12.5%, 16->17 +6.2%, 24->25 +4.2%, 31->32 +3.2%")
    worst = 0.0
    for name, base in BASES.items():
        zoom_seq = sequence(desired(base, s, 256) for s in range(128, 321))
        depth_seq = sequence(desired(base, 256, f) for f in range(230, 283))
        full = [desired(base, s, f) for s in range(128, 321)
                for f in range(230, 283)]
        steps = [b / a - 1 for a, b in zip(zoom_seq, zoom_seq[1:])]
        steps += [b / a - 1 for a, b in zip(depth_seq, depth_seq[1:])]
        if steps:
            worst = max(worst, max(steps))
        print(f"{name}: desired {min(full)}..{max(full)} px, "
              f"zoom sweep {zoom_seq}, depth sweep {depth_seq}")
    print(f"max step in any sweep: +{worst * 100:.1f}% "
          f"(old max +50%)")

    sphere = tiles(range(5, 33)) * 2
    head = tiles(range(12, 33)) * 2
    ring = tiles(range(10, 33, 2))
    # v8 detail: eyes x3 offsets, belt, sizes 16/24/32.
    detail = tiles([16, 24, 32]) * 4
    total = sphere + head + ring + detail
    # VRAM layout: system 16 tiles, balls, floor 2, line pool 192,
    # font 96 at tile 1440 (tile space ends at plane B, 0xC000).
    end = 16 + total + 2 + 192
    print(f"VRAM tiles: sphere light+dark {sphere}, head light+dark "
          f"{head}, rings {ring}, detail {detail}, total {total} tiles "
          f"({total * 32 / 1024:.1f} KB)")
    print(f"VRAM layout end tile {end}, font at 1440, "
          f"free {1440 - end} tiles ({(1440 - end) * 32 / 1024:.1f} KB), "
          f"of 64 KB VRAM")
    if end > 1440:
        print("FAIL: ball tiles overlap font tiles")
        return 1
    if worst > 0.21:
        print("FAIL: size step over 21 percent")
        return 1
    print("PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
