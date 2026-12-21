# SegaBash

SegaBash is a turn-based ragdoll fighting game for the Sega Genesis /
Mega Drive, inspired by Toribash. Choose a challenge, set the warrior’s
joints, then watch the move play out under physics. The character uses
shaded spheres for joints and pill-shaped sprites for the long bones and
torso.

![A kick in Soccer mode](docs/soccer-preview.png)

## Start a challenge

On the **first title row**, press **Left/Right** to choose a mode. Press
**A** or **Start** to play. Select a joint with **Up/Down**. Tap **A** to
contract it, **B** to extend it or **C** to toggle hold and relax.
Tap **Start** for five simulation steps. Hold it and use Up/Down to
choose an exact step count, then release to run.

| Mode | Goal | Try this from guard at the default settings |
| --- | --- | --- |
| Rope Hit | Land one strike worth at least 500 force points. The ball swings on a fixed-length rope. | Extend Elbow R, contract ABS and Pec R, then tap Start. |
| High Jump | Raise the hips 5 m above their starting height. This mode defaults to 10% gravity. | Contract ABS and both hips, knees and ankles for 20 steps. Extend all seven for another 98 steps. |
| Advance | Travel 5 m along the starting forward axis without raising the hips more than 1 m above their starting height. | Keep both knees extended. Alternate 10 steps extending ABS, both hips and ankles with 10 steps contracting those five joints. Repeat until clear. |
| Dojo | Break the plank with a downward hand or foot strike of at least 250 points. | Extend Shoulder R and tap Start. |
| Soccer | Kick with either foot. The whole ball must cross the goal line between the posts and under the bar. | Contract Hip R and play five turns. |
| Free Play | Practice without props or scoring. | Try the moves below or experiment with combo presets. |

A score stays cleared until you undo the winning turn or start again.
**Y** or **A+B+C** opens the menu. Use **Undo Turn** to retry a move,
**New Sequence** to restart this challenge or **Main Menu** to switch modes.
Finish & Play saves the mode, settings and commands. Older saves still load
with their original free-flying training ball.

### Edit, preview, approve

Planning starts in **PRED SINGLE**, the editing mode. Set each joint
individually. The warrior itself flips every 16 frames between the current
pose and where the selected limb alone would move over one turn. Hold and
relax show no flip for that joint.

Press **A+B** for **PRED FULL**. The game first caches the full five-step
forecast, one solver step per idle input poll, showing **PRED FULL ...**
while it computes. Then the warrior flips every 16 frames between the
current pose and the full predicted pose, with all commands, support,
gravity and momentum included. No ghost outline is drawn. The forecast
leaves the fighter, props, recording and undo history alone, and moving
the joint cursor does not invalidate the cache. Any command edit does.

In full preview, tap **Start** to approve and play the turn, or hold Start
to choose a longer run. Press **A+B** to return to single editing with the
commands unchanged. A direct joint edit, selection move or combo action
also returns to single and applies. After an approved turn, planning is
back in single for the next edit. **A+B+C** still opens the menu and never
switches preview mode.

The floor has half-meter ticks and meter crosses. Gold marks the origin.
**D** is horizontal distance from guard in any direction. **H** is hip
height above the floor. **BEST** tracks the jump rise or forward progress
until the challenge ends. **FORCE** is an arcade impact score based on
closing speed. Rope Hit keeps the strongest strike. The mass setting
changes ball launch speed. Props do
not apply recoil to the warrior.

## Physics

The visible balls follow 16 oriented boxes: head, chest, abdomen and
pelvis, plus three for each arm and leg. ABS flexion is shared between
the abdomen and chest. `src/boxes.c` solves the whole figure as one body
whose shape the joints change.

- **Weight:** each box has a human share of the body mass and its own
  inertia. The centre of mass is worked out from the pose every step.
  Standing in guard it sits just below the navel, about 55% of the way
  up. A deep fold or a pike moves it outside the body. Once it passes
  the edge of the feet the warrior tips over.
- **Momentum:** speed and spin carry on until something stops them. In
  the air angular momentum is kept, so tucking the limbs spins the
  warrior faster and opening out slows the spin. Swinging one limb
  turns the rest of the body the other way.
- **Ground:** up to eight floor contacts push back with friction equal
  to the load on them. A planted foot holds while the leg drives the
  hips over it, and slips when pushed harder than its load allows.
- **Muscles:** every joint has a top speed and a torque limit, so a
  loaded knee opens much slower than a free one.
- **Air:** still air presses equally from all sides, so its pressure
  cancels out. What remains is drag, read from a 64-entry table by
  speed and scaled by how spread out the body is. It is about four
  times real air, to make it noticeable.

Relaxing every joint lets the warrior collapse and settle, then sleep
until a command changes. Arms and legs stop on contact with the body,
so a blocked movement can end short of its target.

### Power, gravity, target mass and audio

Select POWER, GRAVITY or MASS on the title screen and tap or hold Left/Right.
All three range from 10% to 500% in 10 percentage point steps. A adds one
step and B subtracts one. Defaults are 200% power, 100% mass and 100% gravity
except in High Jump, which remembers its own gravity setting.
Power scales drive and hold torque. Joint speed ramps up by 25% from
100% to 200% power and stays capped above that to protect collision
checks. Floor friction and air drag are unchanged. Play Final restores
the recorded settings, including older saves with the original toggles.

Up/Down previews the blocked-limb smack. Confirm previews the landing
thump. The two XGM samples use 5,632 bytes of signed 8-bit mono PCM at
14 kHz. The smack is a 256 ms cut of the supplied MP3. The landing is
a synthesized impact. A jam plays once until motion resumes or the
command changes. The landing cue rearms after about 2.4 cm of clearance.
Replay stores the two event bits per simulation step separately from poses.

Try these from guard at 1X power and 100% gravity. Joints not named stay on hold, and one turn is
five steps.

| Move | Turns | Commands |
| --- | --- | --- |
| Stride, about 1 m | 2 | Contract GLUTE R |
| | 6 | Hold GLUTE R, extend HIP R, contract HIP L |
| | | Hold everything |
| Step forward, about 0.5 m | 1 | Contract ANKLE R and HIP L |
| | 1 | Hold HIP L |
| | 3 | Extend HIP R and ANKLE R |
| | | Hold everything |
| Step back, about 0.35 m | 1 | Extend GLUTE L |
| | 3 | Hold GLUTE L |
| | 1 | Contract HIP R, extend ANKLE R and HIP L |
| | | Hold everything |
| Jump, about 0.7 m | 4 | Contract ABS, both HIPS, KNEES and ANKLES |
| | | Extend all of them |
| Flip | 3 | Contract ABS, both KNEES and ANKLES |
| | 2 | Extend both HIPS |
| | 3 | Extend both KNEES |
| | 4 | Contract both HIPS and KNEES |

Run `make -C host test` for the box solver and the older point solver.
Saves record commands. Changes to the physics solver can affect older replays.

## Warrior and sequence controls

The camera follows the warrior at screen center. During high jumps the
floor can leave the frame. The joint panel stays on the left.

- Tap or hold Up/Down to navigate all 18 joints in order, wrapping at
  the ends. B+Up jumps to UPPER (ABS, shoulders and elbows), B+Down to
  LOWER (hips and knees), and B+Left or B+Right to EXTRA (neck, pecs,
  wrists, glutes and ankles).
- Release A to contract, B to extend or C to toggle hold/relax. Left/Right
  rotates the view. A+Up/Down tilts it during planning. Mode/Z or
  Start+Left/Right cycles views. X applies a debug translation in Free Play
  and legacy training only.
- **Combo presets** apply several joint commands together. Hold C and tap
  Down to start a draft in a free slot. If full, the selected slot is used.
  Release C and edit joints. C+Right saves to SRAM. C+Up applies the
  selected preset without advancing time. C+Left loads it for editing.
  Untouched joints keep their state. C1 through C4 shows the selected
  slot and REC indicates a draft. Select the COMBO menu row, use Left/Right
  to switch slots and press A to return. Switching slots discards a draft.
- **Undo Turn** in the sequence or replay menu removes the last segment,
  a five-step turn or a whole run, and any pending edits. The most recent segment has an exact physics
  checkpoint. Further undos rebuild from the remaining commands.
  Undo leaves the saved final intact until Finish & Play.
- Tap Start to calculate five steps, then watch the ten-frame move.
  Hold Start to run a chosen number of steps with the current joint
  commands. The prompt starts at 1 step. Tap Up or Down for exactly
  one more or fewer, hold either to accelerate up to 500 steps, and
  release Start to run. Setting 0 and releasing cancels. A run is one
  recorded segment, so replay, Finish & Play and Undo Turn reproduce
  or remove exactly those steps. The recording holds 5,120 steps in
  total, and the prompt maximum drops when less room remains.
  Open the sequence menu with **A+B+C** or Y.
  Release all three buttons before selecting an option. Choose with
  Up/Down, confirm with A or return with B.
- **Finish & Play** commits any pending edits as one last five-step turn,
  saves the final and replays all turns from guard without planning pauses.
  Live play caches each step's coordinates. Playback interpolates on the
  display clock, targeting 60 Hz on NTSC and 50 Hz on PAL with one step
  per refresh (twice the former replay speed). Missed refreshes skip display samples. Physics is idle during
  playback. The fighter and target caches hold 128 steps at full resolution. Longer
  sequences progressively double the sample spacing and keep both ends.
  With no pending edits it ends on the last played turn. To finish on
  an unchanged pose, play a turn before opening the menu.
- Playback loops at the current camera angle. Rotate with Left/Right,
  or hold B and use the D-pad. Tap B, Y or A+B+C to open the replay menu. Choose Replay Again,
  Continue from the final pose or New Sequence. Continue restores the full solver state. Starting over leaves
  the last SRAM save intact until the next Finish & Play. Select Play Final
  on the title screen after restart. Loading rebuilds the cache once from
  SRAM commands. Replay Again reuses it. Camera rotation stays available.
- Each joint edit, X press and turn boundary takes one byte of the
  1,024-byte recording. A run boundary takes four bytes. One byte is reserved to finish the current turn.
  At capacity the menu opens instead of losing an input silently.
  The save stores gameplay commands, excluding camera motion and pauses.
  It uses two alternating SRAM banks for one final. If verification fails,
  RAM ONLY means the replay is available for this session only.

## Title replay and rendering

The title loops through three recorded acrobatic moves, including a
double backward rotation. At 60 Hz the loop lasts 12 seconds. Sixteen-bit
Q8 coordinates occupy 23,058 bytes in ROM. Each display frame interpolates
two poses. The solver runs for gameplay, forecasts, the initial
cache rebuild of a saved final and explicit benchmarks. STATS starts those benchmarks on demand.

To regenerate the title data after a physics change, run
`make -C host bake_attract` and redirect `host/bake_attract` to
`src/attract_poses.h`. The host generator runs each take once.

### Warrior proportions and graphics budget

![Front view of the warrior in guard](docs/warrior-front.png)

The projection puts joint centers 10% farther apart at equal zoom. Props
and the floor use the same projection. Bone lengths, collision checks and
all measurements in meters stay in physics coordinates. Automatic framing
can zoom out for a wide pose.

The 21 joints and landmarks use a copper and ceramic palette with a red
torso and black visor. Nine capsules connect the limbs and trunk. The
renderer picks from three lengths, seven angles and their reflections.
It skips a capsule when its ends overlap too closely. Optional BONES
adds thin lines below the sprites.

Run `python3 -B tools/check_sizes.py` to compare the reference T-pose
with the neutral guard. It reads the first baked pose, sprite diameters
and capsule widths. The reference is approximately 198 pixels tall.
Measurements are percentages of standing height at neutral zoom and
depth. The two spans are measured center to center.

| Measurement | Reference estimate | Previous fighter | Current fighter |
| --- | ---: | ---: | ---: |
| Head diameter | 17.2% | 15.1% | 17.1% |
| Shoulder diameter | 11.1% | 11.1% | 11.2% |
| Knee diameter | 7.6% | 10.5% | 8.3% |
| Shin width | 8.1% | 11.1% | 8.3% |
| Shoulder span | 25.8% | 24.1% | 23.9% |
| Hip span | 15.2% | 14.4% | 14.3% |

Across these six dimensions the mean absolute difference fell from
about 1.8 to 0.6 percentage points. The largest remaining gap is shoulder
span. The measurements leave out differences in pose, color and
shading. Sprite rounding and viewing angle also affect the result.

The generated graphics use 1,070 tiles, including 159 for capsules.
After the dynamic layers, backdrop and system tiles, 81 tiles remain
before the font. Rebuild the art and release ROM with `sh tools/build.sh`.
Run `make -C host test` to check the goals, forecast, physics and saves.

### Live turn playback

Start holds the current pose under CALCULATING while the first chunk
of up to five steps runs. Longer runs calculate and play in five-step
chunks, holding each chunk final pose while the next is calculated.
The game saves the starting pose and every endpoint separately from the
long replay so its compression never removes a step from a live move.
For a settled camera with bones off it also prepares ten sprite attribute
tables, each with matching floor projection and camera framing. Playback
queues one table per refresh, alternating midpoints and endpoints. Impact
sounds play at the corresponding endpoints. A missed refresh stretches
the move. The ten samples take about 167 ms at 60 Hz or 200 ms at 50 Hz
if all deadlines are met, plus the initial calculation time.

Each table has room for 34 eight-byte entries including the selection
ring, visor, target and shadow. The tables, framing data and six fighter
and target poses share storage with the full replay backup.
The sprite artwork stays in VRAM. The floor
and HUD still update during playback. Turning the camera switches the
rest of that move to drawing from the saved poses. Moving cameras and
skeleton lines use that path from the start. Neither path advances physics.
Finish & Play retains its independent display clock.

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
