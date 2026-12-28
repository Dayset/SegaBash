# Sprite budget for two regular warriors

The parallax build at 7de288f can fit two regular warriors in the 80-entry
sprite table in a plain arena. With the original layout, both bodies often
need the same scanlines. H40 allows 20 sprite boxes and 320 pixels of
sprite width per row. Transparent padding counts. Zoom alone is insufficient.

## What fits

One warrior has 21 landmarks, up to nine capsules, a visor and a shadow.
The selection entry remains reserved even when hidden. The background uses
planes, with one extra sprite when the glint is in view. A full single
warrior in that scene takes 34 entries and leaves 46. The theoretical pair
takes 66 and leaves 14, assuming one shared selection entry. A target and
24 rope pieces can take that to 91, before the four possible prediction
markers. The earlier 75-sphere stress test is a different model.

First guard key, angled camera, scale 256, mirrored warriors:

| Layout | Entries | Peak count | Peak width | New tiles |
| --- | ---: | ---: | ---: | ---: |
| Original | 66 | 24 | 512 | 0 |
| Remove covered sprites | 62 | 24 | 512 | 0 |
| Also trim hidden outer columns | 62 | 24 | 448 | 0 |
| Pack exposed pixels by palette | 52 | 6 | 176 | 244 |

The host tool uses the game's Q8 showcase keys, sine table and generated
sphere, visor and capsule masks. It models the renderer's projection, size
selection and sorting in Python. Update it if the draw list, palettes or
projection change. The origin is fixed at ground row 196. Both players use
the same scale and view. The mirror test reflects the finished body and the
offset test pairs key i with (i+74) modulo 183. Every body includes a shadow,
including airborne poses. Offscreen rows are charged. The counters include
one inactive ring and the view-dependent glint, with no props or markers.

At neutral zoom the unmodified solo table used 28 to 34 entries over 915
keys and views. Removing hidden sprites saved 4.24 entries on average.
The original mirrored pairs overflowed in 910 of 915 cases. After removal
and column trimming, 883 still overflowed. At scale 128 that last figure
was 635. These are stress samples, not expected rates in actual gameplay.

## Alternative for planning or prepared animation

Resolve each body's frontmost ink at each pixel. Group occupied cells by
palette and row, up to four tiles wide. Join identical horizontal runs for
up to four rows. Emit one column-major sprite per rectangle. Different
palettes in the same cell need separate tiles. The probe charges the full
cost of two sets of graphics even when mirrored.

| Q8 zoom | Peak entries | Peak count | Peak width | Peak new tiles |
| ---: | ---: | ---: | ---: | ---: |
| 128 | 38 | 13 | 288 | 128 |
| 136 | 40 | 13 | 288 | 142 |
| 142 | 44 | 14 | 320 | 144 |
| 143 | 44 | 14 | 320 | 150 |
| 160 | 50 | 14 | 352 | 172 |
| 256 | 78 | 20 | 432 | 354 |

Maxima can occur on different frames. For any two tested bodies at the same
view, zoom and origin, each additive cost is bounded by doubling the larger
contributor, row by row. The mirror sweep includes that pair. This bound
does not cover new poses, subpixel camera changes, changed depth order or
extra effects. It says nothing about interleaving two fighters' limbs.

Start at 128 for a planning prototype. The current 12 free tiles cannot
hold these graphics. The 145-tile LINE_POOL could be reused only after
clearing and disabling its existing overlays. With one buffer, scale 128
can require 4,096 bytes of tile transfers plus the sprite table. Check
the budget alongside scenery DMA, sound and game logic. Measure 68000
composition time before attempting live playback. Scale 142 has no row
width margin and only one tile in reserve. It was the highest passing
scale in a host sweep of every integer from 128 through 160.

## Reproduction

Run from the project root with Python 3. No SGDK build is required.

```sh
python3 -B tools/check_duel.py --verify --csv counts.csv
python3 -B tools/check_duel.py --scale 136 --scale 142 --scale 143
python3 -B tools/duel_probe.py out/duel.bin --scale 128 --reference expected.rgb
```

The verifier decodes the packed tile stream and checks palette and ink
against the source composition. The CSV overflow flag checks the sprite
table and row limits. Compare extra_tiles with available memory separately.
The optional reference needs about 188 MiB. The standalone NTSC test plays
183 keys at each of five cameras and stops on its final pair. It uses a
flat background, blank boxes for shadows and glint, and precomputed data.
There is no game logic, parallax transfer, audio playback or input.

BlastEm 0.6.3-pre captured 915 frames per ROM at the VDP register write
$8F06 on line 225. Compare the 320 by 224 active area as packed RGB24
against the reference, excluding startup. All 2,745 frames matched.

| Scale | ROM MD5 |
| ---: | --- |
| 128 | 85ca842e92592e44d4e47f4539735b9e |
| 136 | 7ff580bd14fc855475e6d814d967d189 |
| 142 | a97b95229f947c5a8febafdb21202a8d |

This experiment changes no game code. No hardware or second emulator run.
