# SegaBash

A turn-based ragdoll fighting game for the Sega Genesis / Mega Drive,
inspired by Toribash. Fighters are built entirely from sphere sprites,
in the tradition of Ballz 3D (1994): no polygons, no rotation, depth
is just a bigger or smaller pre-rendered ball.

You do not punch or kick directly. Time pauses, you set the state of
each joint (contract, extend, hold, relax), then a fixed number of
frames plays out under physics. Single-fighter sandbox for now:
plan a move, watch it play out, plan the next.

## Experimental box physics

This branch starts from PR #14. The visible balls follow 16 oriented
boxes. The head, chest, abdomen and pelvis have one box each. Each arm
and leg has three. Forward ABS flexion is shared between the abdomen
and chest, reaching 110 degrees relative to the pelvis. Shared anchors keep limb lengths fixed. Relaxing
every joint lets gravity fold the warrior to the floor. Once supported
and settled, it sleeps until a command changes or it is lifted.

The solver approximates rotational inertia per hinge. It supports root
pitch and roll, uses static floor grip and limits joint travel on
self-contact. A blocked movement can stop short of its target. A saved
command sequence can produce different poses on PR #14 and this branch.
Try these moves from guard, keeping the other joints held.

- Contract ABS for five turns to fold forward past 90 degrees.
- Contract both shoulders and extend both elbows for five turns to
  reach straight overhead with the hands.
- Contract both hips and knees for two turns, then extend all four
  joints. Each planted foot contributes to takeoff according to knee
  bend. A free leg cannot add lift in midair.
- For a backflip, extend ABS while contracting both hips and knees
  for two turns. Keep ABS extended and extend both hips and knees.
  Advance through the jump. Pitch and roll can cross upside down
  without stopping at 180 degrees.

Run `make -C host test` for both solvers. The box tests include 100
repeatable move sequences followed by full relaxation.

## Warrior and sequence controls

The current fighter draws 27 shaded balls. All 21 landmarks remain,
with one midpoint on each forearm, thigh and shin. The selection ring,
eyes and shadow bring the maximum to 30 sprites. The older captures
below show the earlier artwork.

The floor uses half-metre ticks and metre crosses. Gold marks the world
origin. DIST measures horizontal displacement of the pelvis from guard.
HIP HEIGHT measures pelvis height above the floor, including in replay.

- Tap Up/Down to move one row or hold to repeat through joints and menus. Right and left are adjacent for each pair,
  including HIP R, HIP L, KNEE R and KNEE L. Release A to contract, B to extend
  or C to toggle hold/relax. Left/Right rotates the view. Mode/Z cycles views
  or hold Start and tap Left/Right. X applies the debug translation.
- Tap Start to play five steps. Open the sequence menu with **A+B+C** or Y.
  Release all three buttons before selecting an option. Choose with
  Up/Down, confirm with A or return with B.
- **Finish & Play** commits any pending edits as one last five-step turn,
  saves the final and replays all turns from guard without planning pauses.
  Live play caches each step's coordinates. Playback interpolates on the
  display clock, targeting 60 Hz on NTSC and 50 Hz on PAL with one step
  per refresh (twice the former replay speed). Missed refreshes skip display samples. Physics is idle during
  playback. The 16 KiB cache holds 128 steps at full resolution. Longer
  sequences progressively double the sample spacing and keep both ends.
  With no pending edits it ends on the last played turn. To finish on
  an unchanged pose, play a turn before opening the menu.
- Playback loops at the current camera angle. Rotate with Left/Right.
  Press B, Y or A+B+C to open the replay menu. Choose Replay Again,
  Continue from the final pose or New Sequence. Continue restores the full solver state. Starting over leaves
  the last SRAM save intact until the next Finish & Play. Select Play Final
  on the title screen after restart. Loading rebuilds the cache once from
  SRAM commands. Replay Again reuses it. Camera rotation stays available.
- Each joint edit, X press and turn boundary takes one byte of the
  1,024-byte recording. One byte is reserved to finish the current turn.
  At capacity the menu opens instead of losing an input silently.
  The save stores gameplay commands, excluding camera motion and pauses.
  It uses two alternating SRAM banks for one final. If verification fails,
  RAM ONLY means the replay is available for this session only.

## Earlier captures and benchmarks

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

Title options include stats, skeleton lines and free camera.

V16 physics: Toribash-style joints. Limb joints are hinges with
hard angle ranges (no backward bending), contract/extend drive to
the range end like Toribash, pec swings the arm horizontally and
shoulder raises it, hip raises the leg and glute spreads it. See
the v16 section of docs/spike.md.

V15 look: shaded sphere sprites (dark rim, lit dithered ramp,
specular), limbs as tapered ball chains, crimson top, indigo
pants, gold gloves and boots, 51 balls. See the v15 section of
docs/spike.md for before/after numbers.

This is an unofficial fan project, not affiliated with Sega or with
Toribash / Nabi Studios.
