"""Check SegaBash H40 (320x224, non-interlaced) sprite budgets offline.

Supply big-endian VRAM bytes starting at sprite table entry zero, captured
after VBlank. Include every linked entry (up to 640 bytes). Example:
    python3 tools/check_sat.py guard-front.bin guard-side.bin

Counts full tile widths, even for transparent or horizontally clipped
sprites. This is a conservative budget check, not a VDP masking emulator.
Exit 0 for a pass, 1 for oversubscription, 2 for a bad capture or I/O.
"""
import argparse
from pathlib import Path
import struct
import sys

HEIGHT = 224
MAX_COUNT = 20
MAX_WIDTH = 320
ENTRY = struct.Struct(">HBBHH")


def scan(data):
    if not 0 < len(data) <= 80 * ENTRY.size or len(data) % ENTRY.size:
        raise ValueError("expected 1 to 80 complete 8-byte entries")
    lines = [[] for _ in range(HEIGHT)]
    seen = set()
    index = 0
    while True:
        if index in seen:
            raise ValueError(f"cycle at entry {index}")
        if index >= len(data) // ENTRY.size:
            raise ValueError(f"link to missing entry {index}")
        seen.add(index)
        y, size, link, _, _ = ENTRY.unpack_from(data, index * ENTRY.size)
        top = (y & 511) - 128
        height = ((size & 3) + 1) * 8
        width = (((size >> 2) & 3) + 1) * 8
        for row in range(max(top, 0), min(top + height, HEIGHT)):
            lines[row].append((index, width))
        index = link & 127
        if index == 0:
            return lines


def report(lines):
    counts = [len(line) for line in lines]
    widths = [sum(w for _, w in line) for line in lines]
    bad = [y for y in range(HEIGHT)
           if counts[y] > MAX_COUNT or widths[y] > MAX_WIDTH]
    peak = max(counts)
    pixels = max(widths)
    summary = (f"{peak}/{MAX_COUNT} sprites at y={counts.index(peak)}, "
               f"{pixels}/{MAX_WIDTH} px at y={widths.index(pixels)}, "
               f"{len(bad)} lines over budget")
    if bad:
        y = bad[0]
        summary += f"\n  first violation y={y}, SAT entries in order {lines[y]} (index, px)"
    return bool(bad), summary


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("captures", type=Path, nargs="+")
    status = 0
    for path in parser.parse_args().captures:
        try:
            failed, summary = report(scan(path.read_bytes()))
        except (OSError, ValueError) as err:
            print(f"{path}: {err}", file=sys.stderr)
            status = 2
        else:
            print(f"{path}: {summary}")
            status = max(status, int(failed))
    return status


if __name__ == "__main__":
    sys.exit(main())
