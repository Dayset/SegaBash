# SegaBash

A turn-based ragdoll fighting game for the Sega Genesis / Mega Drive,
inspired by Toribash. Fighters are built entirely from sphere sprites,
in the tradition of Ballz 3D (1994): no polygons, no rotation, depth
is just a bigger or smaller pre-rendered ball.

You do not punch or kick directly. Time pauses, you set the state of
each joint (contract, extend, hold, relax), then a fixed number of
frames plays out under physics. Win by damage, dismemberment, or
knocking your opponent onto the ground wrong.

Status: ROM spike playable in emulator. Two ball-men, pad joint
selection, turn advance with interpolated playback, attract demo,
boot physics benchmark (12 pair-steps/s measured in BlastEm).
See [docs/spike.md](docs/spike.md) for what was built, controls,
measured numbers and known issues, and
[docs/research.md](docs/research.md) for the design research.

Stack: SGDK (C, m68k), fixed-point Verlet physics core shared
between ROM and host tests (`src/physics.c`, `make -C host test`),
BlastEm for verification. Build with `tools/build.sh`, screenshot
with `tools/screenshot.sh docs/spike.png`.

Controls (pad 1): D-pad select joint, A contract, B extend,
C hold/relax, Start advance one turn. Any press leaves demo mode.

This is an unofficial fan project, not affiliated with Sega or with
Toribash / Nabi Studios.
