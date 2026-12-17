# SegaBash

A turn-based ragdoll fighting game for the Sega Genesis / Mega Drive,
inspired by Toribash. Fighters are built entirely from sphere sprites,
in the tradition of Ballz 3D (1994): no polygons, no rotation, depth
is just a bigger or smaller pre-rendered ball.

You do not punch or kick directly. Time pauses, you set the state of
each joint (contract, extend, hold, relax), then a fixed number of
frames plays out under physics. Single-fighter sandbox for now:
plan a move, watch it play out, plan the next.

![SegaBash attract mode rendering, 5 seconds](docs/render-5s.gif)

Attract mode orbit with basic moves, 5 second capture from
BlastEm. Higher quality version: [docs/render-5s.mp4](docs/render-5s.mp4)
(640x448, 30 fps). The gif embeds inline on GitHub, relative
mp4 does not reliably, so both are kept.

Status: v11 merge of v10 with Claude PR #3 (issue #1 camera
pass) plus attract basic moves and straighter guard pose.
Measured merged, BlastEm: planning rotation 30 fps (PR alone
60 at 45 balls, v10 figure is 67 balls), attract orbit 22-25
fps camera turning every frame, 5-step turn 53-58 frames,
bench p9 ln66 dr56 pj336, sprites 74 of 80, scanline worst
side 20 angled 21 front 24 back 20 of 20, zoom 115-116
percent. Attract showcases punch, noobclap, kick, shovel and
suplex with the move name on the title screen. See the v11
merge section of docs/spike.md.

Status: v10 playable in emulator, single fighter. Dayset ordered
the second player removed completely to free resources; the host
physics core stays two-body capable for replay work. Title
screen with orbiting attract basic moves showcase, guard pose,
67 balls (74 of 80 sprites with overlays and ring) plus
skeleton lines and detail overlays (split L/R pec chest,
torso surface and muscle belly balls, facing eyes,
belt, teal hand and foot rings from the repurposed blue palette
slot), camera presets with free yaw rotation and auto-framing
zoom, HUD sim counters, timers and profile rates. 18 stateful
joints including Toribash pec and glute lateral joints, hinge
bend planes relative to the body frame. Turns are 5 physics
steps at 6 substeps, interpolation 2 frames per step. Physics
9 steps/s, line builds 34/s, draw 18/s, projection 148/s,
sprites 74 of 80, scanline worst side 17 angled 18 front 23
back 22 of 20, zoom 116 percent, measured in BlastEm.
Muscle rates raised toward Toribash (pec 14 to 36 permille
per step, hip/knee to 22), strengths unchanged by measurement. See [docs/spike.md](docs/spike.md) for what was built,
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
the full v10 notes.

This is an unofficial fan project, not affiliated with Sega or with
Toribash / Nabi Studios.
