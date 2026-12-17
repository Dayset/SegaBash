# SegaBash

A turn-based ragdoll fighting game for the Sega Genesis / Mega Drive,
inspired by Toribash. Fighters are built entirely from sphere sprites,
in the tradition of Ballz 3D (1994): no polygons, no rotation, depth
is just a bigger or smaller pre-rendered ball.

You do not punch or kick directly. Time pauses, you set the state of
each joint (contract, extend, hold, relax), then a fixed number of
frames plays out under physics. Win by damage, dismemberment, or
knocking your opponent onto the ground wrong.

Status: v8 playable in emulator. Title screen with orbiting
attract replay, guard pose, 27 balls per fighter plus skeleton
lines and detail overlays (facing eyes, belt, hand and foot
rings), sequential focus planning (P1 full detail, opponent
simplified, then P2, then both-full playback), camera presets
with free yaw rotation and auto-framing zoom, HUD sim counters,
timers and profile rates. 18 stateful joints including Toribash
pec and glute lateral joints, hinge bend planes relative to the
body frame. Turns are 5 physics steps. Physics 7 pair-steps/s,
line builds 18/s, playback draw 24/s, focus draw 30/s,
projection 76/s, scanline worst 14/20 focus and 18/20 playback,
measured in BlastEm. See [docs/spike.md](docs/spike.md) for
what was built, controls, measured numbers and known issues, and
[docs/research.md](docs/research.md) for the design research.

Stack: SGDK (C, m68k), fixed-point Verlet physics core shared
between ROM and host tests (`src/physics.c`, `make -C host test`),
BlastEm for verification. Build with `tools/build.sh`, screenshot
with `tools/screenshot.sh docs/spike.png`.

Controls (pad 1): Start leaves the title screen. In planning,
Start (on release) confirms P1 and switches focus to P2, Start
again plays the 5-step turn with both fighters full detail.
Up/Down select joint, Left/Right rotate
camera, Mode/Z cycles camera presets (3-button fallback: hold
Start, tap Left/Right), A contract, B extend, C hold/relax,
X debug shove. Joint cycle: neck, abs, pec, shoulder, elbow,
wrist per side, glute, hip, knee, ankle per side. See
docs/spike.md for the full v8 notes.

This is an unofficial fan project, not affiliated with Sega or with
Toribash / Nabi Studios.
