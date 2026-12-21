# Palette motion demo

A standalone ROM that tests the two-palette trick before it goes into the
game: several positions of a ball live in one set of sprite tiles, each in
its own bits of the 4-bit colour index, and rewriting one palette line per
refresh picks which position shows. The sprite and its tiles change only
at 30 Hz or 15 Hz, yet the ball steps every frame.

| Row | Sprite updates | Per-frame work |
| --- | --- | --- |
| 60 Hz reference | every frame | sprite table |
| 30 Hz | every 2nd frame | none between updates |
| 30 Hz + 2 palettes | every 2nd frame | one 16-colour palette line (32 bytes) |
| 15 Hz | every 4th frame | none between updates |
| 15 Hz + 4 palettes | every 4th frame | one 16-colour palette line (32 bytes) |
| 15 Hz + 2 palettes | every 4th frame, two tile sets | one palette line, one prebuilt sprite switch on frame 2 |

- **2 palettes:** index = A + 4 x B, three shades per position. Palette A
  maps index i to colour i & 3, palette B to i >> 2.
- **4 palettes:** bit k of the index means "ball here in frame k", so each
  frame has one flat colour plus the backdrop.
- **15 Hz, 2 palettes:** frames 0-1 and 2-3 are two packed tile sets in
  the 2-palette layout, both built at the 15 Hz update. The palette flips
  every frame and the sprite entry points at the second set on frame 2,
  so the ball gets 4 positions per update with 4 colours. Using one tile
  set alone would give only 2 positions per update, which looks like 30 Hz.
- **Tile uploads:** the packed tiles depend only on the shape of the next
  2 or 4 steps. With constant speed they are rebuilt only when the ball
  turns: 8 uploads per 10 s at 3 px/frame for each packed row.
- **Limit:** a pixel whose shown bits are 0 is still opaque, so those
  palette entries are painted the backdrop colour. The trick hides only
  over a flat background.

Controls: Left/Right speed 1 to 8 px per frame, A pause, C step one frame,
B drop shadows, Start moves on: ball, arm, hybrid and 7.5 Hz screens.
The bottom line counts tile uploads for the three packed rows that rebuild
tiles, and the worst scanlines of work (of 262) on update frames and on
the frames between, over each 64 frames.

## Drop shadows (B on the ball screen)

B turns on shadow/highlight mode and puts a shadow-operator sprite (palette 3
colour 15, a 24x6 ellipse) under each ball. Plane B is filled with empty
high-priority tiles so the rest of the screen is not darkened. The mode
itself costs no CPU, tiles or colours beyond palette 3 entries 14 and 15;
each shadow is one more sprite on its lines. Under the packed balls the
shadow is cut off where the other frame's pixels paint the backdrop colour.

## Arm screen

A two-joint arm of 5 balls, three times: true pose at 60 Hz, 15 Hz with
2-palette packs, and 15 Hz with sprite positions interpolated each frame.
Both 15 Hz arms see the same two poses per update. The packs come from a
ROM table (`tools/gen_packs.py`, every step of -8..8 px per axis), so the CPU
builds no tiles; building them in C took about 115 scanlines per update.
Up/Down adds a stand-in for game logic per pose (0 to 160 scanlines of
busy wait), B picks which arms run, and the HUD shows CPU idle time.

Where packed balls overlap, the backdrop-coloured pixels of one ball cover
up to 32 pixels of its neighbours per frame.

## Hybrid screen

Two ways to spend spare time on colour, on the same arm, with the same
logic stand-in, idle meter and a DMA bytes-per-frame readout:

- **Adaptive:** each 4-frame group is either shaded (2 frames x 2 bits, a
  new pose every 2 frames) or flat (4 frames x 1 bit, a new pose every 4
  frames). It goes flat when one pose costs over 100 scanlines and back to
  shaded under 60, deciding only at group starts.
- **Layered:** a flat 4-frame silhouette is always drawn, with poses every
  4 frames; the shaded balls (two 2-bit sets per update) go on top under
  the same 100/60 rule.

The flat packs come from a second ROM table, `src/packs1.h`, indexed by the
ball's whole move over the group (-12..12 px per axis). B picks which arm
runs; read the costs with one arm at a time, since with both, two expensive
poses land in the same frame and overrun it.

## 7.5 Hz screen

The game makes a new pose only every 8th frame. Rows: the true path, the
sprite jumping once per pose, a 2-palette pack holding the ball and the
ball one frame step ahead with the sprite moving two steps every 2nd frame
(8 positions from one pack), and the sprite moved every frame with plain
tiles. The packs for every step of -8..8 px are built once in RAM, and a
pose queues one only when the step changes. In the host check both 7.5 Hz
rows land on the same pixel as the true path at speed 3.

## Measured in BlastEm (CPU idle, one arm or row group at a time)

| Logic per pose | 0 | 20 | 40 | 80 | 160 lines |
| --- | --- | --- | --- | --- | --- |
| Arm, 60 Hz | 99% | 95% | 86% | 68% | 33% |
| Arm, 15 Hz packed | 94% | 91% | 89% | 85% | 77% |
| Arm, 15 Hz lerp | 99% | 97% | 95% | 91% | 82% |
| Adaptive (824 B/frame shaded, 464 flat) | 98% | 92% | 87% | 79% | 82% flat |
| Layered (1224 B/frame with top, 464 without) | 91% | 88% | 85% | 83% | 82% top off |
| Ball, 60 Hz | 99% | 93% | 84% | 67% | 31% |
| Ball, 7.5 Hz rows | 99% | 98% | 97% | 95% | 90% |

The idle meter counts spins from the end of each frame's work to the next
VBlank, against frames with no work.

Build with the game toolchain (`tools/setup-toolchain.sh`): `./build.sh`,
output `out/rom.bin`.

`host/` builds the same `src/main.c` against a small stand-in for the SGDK
calls and writes each VBlank as a PPM frame, for checking without the
toolchain. It is not an emulator. With it, both packed rows match the
60 Hz reference pixel for pixel over 600 frames at speeds 1, 3 and 8
(silhouette only for the 2-colour row).

    cc -I host -o /tmp/preview host/preview.c
    /tmp/preview 600 3 | ffmpeg -f image2pipe -framerate 60 -c:v ppm -i - preview.mp4
