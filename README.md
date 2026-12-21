# SegaBash

SegaBash is a turn-based ragdoll game for the Sega Genesis / Mega Drive,
inspired by Toribash. One warrior, no second fighter. Choose a challenge,
set his 18 joints, preview the move, then approve it and watch physics
play it out. The warrior is built from shaded sphere sprites for joints
and pill-shaped capsule sprites for the long bones and torso. No polygons.

[![SegaBash title attract demo, 10 seconds](docs/render-10s-poster.png)](docs/render-10s.mp4)

[Watch the 10 second title attract demo](docs/render-10s.mp4), captured
from the current PR #25 ROM in BlastEm, 640x480 at 30 fps.

![A kick in Soccer mode](docs/soccer-preview.png)

## Start a challenge

On the **first title row**, press **Left/Right** to choose a mode. Press
**A** or **Start** to play. Select a joint with **Up/Down**. Tap **A** to
contract it, **B** to extend it or **C** to toggle hold and relax.
Tap **Start** for five simulation steps. Hold it and use Up/Down to
choose an exact step count, then release to run.

| Mode | Goal | Try this from guard at the default settings |
| --- | --- | --- |
| Training | Hit the free training ball. Older saves load in this mode. | Extend Elbow R and tap Start. |
| Rope Hit | Land one strike worth at least 500 force points. The ball hangs on an elastic rope. A really strong hit stretches it past three times rest length and sends the ball metres away, still attached. | Extend Elbow R, contract ABS and Pec R, then tap Start. |
| High Jump | Raise the hips 5 m above their starting height. This mode defaults to 10% gravity. | Contract ABS and both hips, knees and ankles for 20 steps. Extend all seven for another 98 steps. |
| Advance | Travel 5 m along the starting forward axis without raising the hips more than 1 m above their starting height. | Keep both knees extended. Alternate 11 steps extending ABS, both hips and ankles with 11 steps contracting those five joints. Repeat until clear. |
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
individually. The warrior itself cycles through four frames of the move,
current pose then steps 2, 3 and 5 of the turn, each held 8 frames,
with **1/4** to **4/4** on the prediction line. Only the selected limb
moves in single preview. Hold and relax show no cycle for that joint.
Every edit restarts the cycle at the current pose.

Press **A+B** for **PRED FULL**. The game first caches the full five-step
forecast, one solver step per idle input poll, showing **PRED FULL ...**
while it computes. Then the warrior cycles the same four frames,
current pose then forecast steps 2, 3 and 5, with all commands, support,
gravity and momentum included. No ghost outline is drawn. The forecast
leaves the fighter, props, recording and undo history alone, and moving
the joint cursor does not invalidate the cache. Any command edit does.

Predicted collisions get a red **X** at the contact spot on the first
frame whose step reaches the contact, and stay on later frames, in both
single and full preview, with **HIT X*n*** for the frame on screen. Body parts hitting each other, floor penetration
or landing impact, a joint stopped by the body, and prop contact all
mark. Resting floor contact and contact already present in the current
pose do not, only new or clearly deeper contact counts. Nearby marks
merge, deepest first, at most four show.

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
closing speed, shown in full with no 999 cap. Ball launch keeps
growing with force past the old saturation, and the Rope Hit rope
is elastic, so a very hard hit stretches it past three times rest
length and the ball jumps metres away and swings wide before it
settles. The rope never breaks. Auto camera zooms out to keep the
far ball and the warrior in frame. Rope Hit keeps the strongest strike. The mass setting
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

### Power, gravity, target mass, abs strength and audio

Select POWER, GRAVITY or MASS on the title screen and tap or hold Left/Right.
All three range from 10% to 500% in 10 percentage point steps. A adds one
step and B subtracts one. Defaults are 200% power, 100% mass and 100% gravity
except in High Jump, which remembers its own gravity setting.
Power scales drive and hold torque. Joint speed ramps up by 25% from
100% to 200% power and stays capped above that to protect collision
checks. Floor friction and air drag are unchanged. Play Final restores
the recorded settings, including older saves with the original toggles.

ABS X on the title screen sets abs strength from X1.0 (default) to X3.0
in half steps, Left/Right to adjust. It scales only the abs motor, in
both contract and extend: torque in full, angular rate cap halfway, so
X3.0 doubles the abs speed cap. Abs and glute base rates are both
8 degrees per tick, glute torque tier unchanged. At 200% power one
5 step turn flexes 31.5 degrees at X1.0 and 77.6 degrees at X3.0, and
extends back from full flexion 24.0 degrees against 76.6 degrees.
The setting is recorded with the sequence, older saves play back at
X1.0. The recorded 999-force recipe (Rope Hit, 200% power, 400%
gravity) now hits for 2300 at X1.0 with the faster base rates.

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
| Jump, about 1.0 m, tumbles forward | 4 | Contract ABS, both HIPS, KNEES and ANKLES |
| | | Extend all of them |
| Flip | 3 | Contract ABS, both KNEES and ANKLES |
| | 2 | Extend both HIPS |
| | 3 | Extend both KNEES |
| | 4 | Contract both HIPS and KNEES |

Run `make -C host test` for the box solver and the older point solver.
Saves record commands. Changes to the physics solver can affect older replays.

## Controls

| Input | Action |
| --- | --- |
| Up / Down | Select joint, all 18 in order, wraps. Hold repeats. |
| B+Left / B+Right | Cycle joint group UPPER, LOWER, EXTRA. |
| Release A | Contract selected joint. |
| Release B | Extend selected joint. |
| Release C | Toggle selected joint hold / relax. |
| PRED SINGLE | Default editing. Warrior cycles 4 frames, steps 0, 2, 3, 5, 8 frames each, selected limb only. |
| A+B | Toggle PRED FULL full-body forecast preview. A+B again returns to single editing. |
| Prediction | Red X marks predicted collision spots, HIT Xn counts them. Resting contact is not marked. |
| Tap Start | Approve and play one turn, five simulation steps. |
| Hold Start | Run prompt. Up adds 1 to 10, then 10 at a time to 500. Down reverses, 20 to 10 to 9. Hold repeats faster, same step size. Release Start to run, 0 cancels. |
| During run | HUD shows progress and remaining, `RUN 135/500 LEFT 365`, then `RUN DONE 500/500`. |
| Left / Right | Rotate camera. |
| A+Up / A+Down | Tilt camera in planning. |
| B+Up | Zoom in toward warrior. Hold repeats. HUD shows CAM MAN. |
| B+Down | Slide camera back wide, floor and props around warrior. Hold repeats. |
| B+C | Reset auto camera framing. HUD shows CAM AUTO. |
| Mode / Z, Start+Left/Right | Cycle camera view presets. |
| A+B+C or Y | Sequence menu: Finish & Play, Continue, Combo, Undo Turn, New Sequence, Main Menu. |
| C+Down, C+Right, C+Up, C+Left | Combo preset draft, save, apply, load for editing. |
| Replay A or Start | Toggle REPLAY NORMAL / REPLAY SLOW. HUD shows the speed and measured fps. |
| Replay Left/Right, B+D-pad | Rotate replay camera. B, Y or A+B+C opens replay menu. |
| Title Up/Down, Left/Right | Title menu, mode and POWER / GRAVITY / MASS / ABS X settings. A or Start plays. |

Auto framing keeps the warrior, his floor shadow and the floor ticks
in frame, including during high jumps, so jump height reads against
the ground. Manual B+Up / B+Down zoom overrides auto framing until
B+C resets it. The joint panel stays on the left. **H** in the HUD is
pelvis height in metres, **D** is horizontal distance from guard.
Wide zoom uses ball sizes down to 3 px and six capsule widths that
follow screen length, so limbs thin with the torso instead of staying
fat or dropping out. The visor hides on a head under 12 px and the
contact shadow shrinks at wide zoom.

- X applies a debug translation in Free Play and Training only.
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
- A run is one recorded segment, so replay, Finish & Play and Undo
  Turn reproduce or remove exactly those steps. The recording holds
  5,120 steps in total, and the prompt maximum drops when less room
  remains. In the sequence menu, release all buttons before selecting
  an option. Choose with Up/Down, confirm with A or return with B.
- **Finish & Play** commits any pending edits as one last five-step turn,
  saves the final and replays all turns from guard without planning pauses.
  Replay runs on a sub-step clock and interpolates warrior and
  prop on every refresh, up to 60 interpolated frames per second.
  **REPLAY NORMAL** advances half a step per refresh from the
  cached pose keys, matching turn playback, so each step gets an
  inbetween frame. **A** or **Start** toggles **REPLAY SLOW**:
  Slow restarts and re-simulates the recorded commands step by
  step at an eighth of a step per drawn frame, interpolating only
  between adjacent steps, never a held keyframe and never a
  straight line to a distant decimated key, so it shows the full
  limb range even after a 500-step run. The HUD shows the measured
  replay fps.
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
renderer picks from six lengths, seven angles and their reflections,
with capsule width following screen length down to a 6x3 capsule at
wide zoom. It skips a capsule only when its ends are under 5 px apart.
Optional BONES adds thin lines below the sprites.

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

## Build and test

Toolchain setup is in `tools/setup-toolchain.sh` and
`docs/toolchain.md`. With the toolchain in place:

```sh
make -C host test
sh tools/build.sh
python3 -B tools/check_sizes.py
```

`tools/build.sh` regenerates sprite and backdrop headers, builds the
release ROM to `out/rom.bin`, 393,216 bytes, and runs the m68k
alignment check on the linked ROM. Host tests cover physics, box
solver, challenges, preview workflow, camera framing, run amount and
remaining counter, sequence recording, SRAM recovery and replay hashes.
Screenshot with `sh tools/screenshot.sh docs/spike.png` in BlastEm.

Stack: SGDK C for m68k, fixed-point physics shared between ROM and
host tests, BlastEm for verification. Design research is in
`docs/research.md`, build history and measured numbers in
`docs/spike.md`.

## Status

This README describes the PR #25 branch, `muse/gpt-modes-patch`,
stacked on PR #24, the ball capture address error crash fix. Main is
`380a973`. PR #25 adds challenge modes, capsule warrior, single and
full preview, run amount and remaining counter, floor-visible auto
camera and manual zoom. Nothing in PR #24 or PR #25 is merged until
Dayset playtests and gives the verdict. Merge order is #24 first,
then #25.

The palette motion demo is separate work on Claude branch
`claude/palette-motion-demo`. It is not in this PR and not in this ROM.

This is an unofficial fan project, not affiliated with Sega or with
Toribash / Nabi Studios.
