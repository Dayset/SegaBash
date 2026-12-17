# SegaBash

A turn-based ragdoll fighting game for the Sega Genesis / Mega Drive,
inspired by Toribash. Fighters are built entirely from sphere sprites,
in the tradition of Ballz 3D (1994): no polygons, no rotation, depth
is just a bigger or smaller pre-rendered ball.

You do not punch or kick directly. Time pauses, you set the state of
each joint (contract, extend, hold, relax), then a fixed number of
frames plays out under physics. Single-fighter sandbox for now:
plan a move, watch it play out, plan the next.

Status: camera pass for issue #1 on top of v9: planning rotation
60 fps (was 12 loops/s with 2 yaw updates/s), attract orbit
32 fps with the camera turning every frame (was 10 loops/s,
1 yaw update/s), 5-step turn 52 frames (was 84). See the issue #1
section of docs/spike.md.

Status: v9 playable in emulator, single fighter. Dayset ordered
the second player removed completely to free resources; the host
physics core stays two-body capable for replay work. Title
screen with orbiting attract replay of one fighter, guard pose,
45 balls plus skeleton lines and detail overlays (facing eyes,
belt, teal hand and foot rings from the repurposed blue palette
slot), camera presets with free yaw rotation and auto-framing
zoom, HUD sim counters, timers and profile rates. 18 stateful
joints including Toribash pec and glute lateral joints, hinge
bend planes relative to the body frame. Turns are 5 physics
steps at 6 substeps, interpolation 2 frames per step. Physics
9 steps/s, line builds 34/s, draw 26/s, projection 148/s,
sprites 52 of 80, scanline worst 14 of 20, measured in
BlastEm. See [docs/spike.md](docs/spike.md) for what was built,
controls, measured numbers and known issues, and
[docs/research.md](docs/research.md) for the design research.

Stack: SGDK (C, m68k), fixed-point Verlet physics core shared
between ROM and host tests (`src/physics.c`, `make -C host test`),
BlastEm for verification. Build with `tools/build.sh`, screenshot
with `tools/screenshot.sh docs/spike.png`.

Controls (pad 1): Start leaves the title screen. In planning,
Start (on release) plays the 5-step turn, then back to
planning. Up/Down select joint, Left/Right rotate camera,
Mode/Z cycles camera presets (3-button fallback: hold Start,
tap Left/Right), A contract, B extend, C hold/relax, X debug
shove. Joint cycle: neck, abs, pec, shoulder, elbow, wrist per
side, glute, hip, knee, ankle per side. See docs/spike.md for
the full v9 notes.

This is an unofficial fan project, not affiliated with Sega or with
Toribash / Nabi Studios.
