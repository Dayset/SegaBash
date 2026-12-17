# SegaBash: research and design

Status: research first, no code yet. Repo: Dayset/SegaBash, created 2026-12-16.
Name SegaBash chosen by Dayset, avoids shipping under the Toribash name.

## 1. Why this fits the hardware unusually well

Three facts line up:

1. **Toribash bodies are already spheres.** A fighter is 20 hinge joints
   (neck, chest, lumbar, abs, 2x pec, shoulder, elbow, wrist, glute, hip,
   knee, ankle) plus 2 grabbable hands. Each joint has 4 states:
   contract, extend, hold, relax. Time is paused while both players set
   joints, then the game advances a fixed number of frames (10 by default,
   20 in Aikido, 50-70 in Judo/Wushu). Win by damage score, dismemberment,
   or disqualification (anything but hands/feet touches the ground, or
   touching ground outside the dojo).
2. **Ballz 3D (1994, PF.Magic, Genesis + SNES) proved the rendering.**
   Fighters built entirely from pre-rendered spheres, chosen by lead
   programmer Keith Kirby explicitly because spheres save processor power,
   look the same from any camera angle, and are easy to represent in code.
   No rotation, no polygon fill, no per-angle art: a sphere at any depth
   is the same sprite, just a different pre-rendered size.
3. **Turn-based play hides the CPU budget.** The 68000 at 7.67 MHz with no
   FPU does not have to simulate two ragdolls at 60 Hz in real time.
   Planning is paused (unlimited CPU for the ghost preview), and a turn
   can be simulated after both players lock in, then played back from
   recorded positions. Physics rate and render rate are decoupled.

The Adventures of Batman & Robin (Genesis, Clockwork Tortoise) is the
other reference: boss-scale sphere/globe clusters and heavy sprite
scaling/rotation illusions on stock hardware, all pre-rendered sprites
plus raster tricks, no add-on chip. Same toolbox, bigger sprites.

## 2. Hardware budget (the numbers that decide the design)

- 320x224 (H40), 64 KB VRAM, 64 KB work RAM, 4 palettes of 16 colors.
- 80 hardware sprites total, **20 per scanline**, max 32x32 px each.
  The scanline limit, not the total, is the binding constraint.
- No hardware scaling or rotation. Every sphere size is pre-rendered art.
- DMA to VRAM roughly 7 KB per VBlank (NTSC). Sphere tiles are static,
  loaded once, so this barely matters after boot.
- 68000, no FPU: all physics in fixed point (SGDK fix16/fix32 or our own
  8.8 / 16.16). Floats would blow the frame budget.

### Sprite count estimate

Per fighter, draw balls along the bones, not just at joints:

- 20 joint balls + head + 2 hands + 2 feet = 25
- Torso fill: chest, stomach, pelvis = 3
- Limb fill: 1 mid-ball per upper/lower arm and leg = 8
- Total ~36 per fighter, **72 for two**. Under 80, but no room for
  effects, HUD sprites, or blood.

Trim options, in order of preference:

- Joint balls only + head/hands/feet (25 per fighter, 50 total). Limbs
  read as dotted lines of balls, very Toribash, leaves 30 sprites for
  blood, grab markers, selection cursor, score popups.
- Mid-balls only on thighs and torso (the thick parts), ~29 per fighter.
- Scanline overflow: when both bodies grapple horizontally, one scanline
  can cross more than 20 balls. Mitigate by sorting by depth and rotating
  which balls drop each frame (classic flicker), or shrinking ball sizes
  so fewer share a scanline. Must be tested early, this is the main
  visual risk.

### Sphere art

Pre-render 5-7 sizes per ball type (e.g. 8, 12, 16, 20, 24, 28, 32 px),
one shaded sphere each, 2 palettes (red Tori, blue Uke) plus joint-state
tints. Depth picks the size, depth also sets sprite priority order.
VRAM cost is small: a 32x32 ball is 16 tiles, all sizes of one ball
under 40 tiles. Several ball styles (joint, limb, head) still fit easily.

## 3. The real design decision: 3D or 2D plane?

### Option A: true 3D, fixed camera (faithful)

- All 20 joints, each a hinge around its real axis. Pec/chest/lumbar/
  glute move limbs out of the facing plane, exactly like Toribash.
- Camera fixed at a slight angle so depth (Z) is readable; fighters start
  facing each other along X. No camera rotation control (D-pad is busy),
  maybe L/R or hold-button to swing camera 90 degrees during planning.
- Physics: 3D Verlet points + distance constraints (see section 4).
  42 points, ~60 constraints for both fighters. Feasible because of
  turn-based precompute, tight if run live at 60 Hz.
- Risk: readability. Selecting a joint and predicting out-of-plane motion
  on a 320x224 screen with no mouse is the whole UX problem. The ghost
  preview is not optional, it is how the player reads depth.

### Option B: 2D side plane (Genesis-native)

- Fighters fight in one plane, like a normal 2D fighter. Out-of-plane
  joints (pec, chest twist, lumbar, glute) are cut or remapped.
  Remaining: neck, abs, shoulder/elbow/wrist x2, hip/knee/ankle x2
  = 14 joints, left/right limbs overlap in depth order only.
- Physics is 2D Verlet, half the math, no depth sorting headaches,
  scanline budget easier, every joint selectable by pointing at it.
- Risk: it stops being Toribash and becomes a ragdoll dueler. The
  grappling, twisting, and weird angles that make Toribash are gone.

### Recommendation

Prototype A first, but as a physics + rendering spike, not a game:
two ball-men standing, gravity, hold/relax, one contract/extend,
ghost preview. If depth readability fails on real pixels, fall back to B
with the same engine (2D is 3D with Z locked). Decide from the spike,
not from argument.

## 4. Physics approach

Verlet integration with distance constraints (Jakobsen, "Advanced
Character Physics", GDC 2001). Points store current and previous
position; velocity is implicit. Bones are distance constraints solved
by iterative relaxation: nudge each pair toward rest length, repeat
3-6 passes. This is the standard cheap ragdoll and it suits fixed point:

- No explicit velocity, no torque, no matrix solving.
- Joint states become angle targets: contract/extend apply a small
  positional pull rotating the child segment toward a target angle;
  hold stiffens the angle constraint; relax removes it.
- Angle limits (elbow/knee bend one way) as min/max distance constraints
  between the segments either side of the joint. Cheap and stable.
- Ground: clamp Y, friction by damping horizontal implicit velocity.
  DQ check is just "which body part touched".
- Collision between fighters: sphere vs sphere between body parts,
  push apart along the line of centers. 21x21 pairs is 441 checks;
  broad-phase by distance squared in fixed point, only resolve close
  pairs. Damage from closing velocity at contact; dismemberment when
  constraint stretch or impact exceeds a threshold, then the limb
  becomes free balls (which the renderer already knows how to draw).
- Grab: hand in grab state sticks to the first part it touches
  (extra distance constraint until released).
- Determinism: fixed-point Verlet with fixed step is deterministic,
  which gives replays for free (store joint states per turn, tiny)
  and makes 2P lock-in trivially fair. No netplay on Genesis, but
  replay playback and ghost both reuse the same sim.

Turn structure: planning (paused, ghost sim of own fighter vs frozen
opponent, computed across frames while the player thinks) -> both lock
in -> simulate N frames, record positions -> playback at 60 fps with
interpolation if physics ran slower -> repeat. Match length, frames per
turn, gravity, DQ on/off, dojo size = mode presets (Aikido-like,
Judo-like, Wushu-like) as data, not code.

## 5. Controls (the hard part)

Genesis pad: D-pad, A/B/C, Start (6-button adds X/Y/Z, Mode).
20 joints x 4 states, no mouse. Design:

- D-pad moves a selection cursor joint to joint (nearest joint in that
  screen direction), selected ball flashes / gets a ring sprite.
- A = contract, B = extend, C = toggle hold/relax. Or A cycles state
  forward, B backward, C hold/relax. Test both in the spike.
- Start (or A+B) = lock in / advance turn. During planning, ghost
  updates live after each change.
- Shortcut layer, essential for playability: preset poses and joint
  groups (both knees, all hold, all relax) on X/Y/Z or hold+direction.
  Toribash veterans think in whole-body moves; per-joint-only entry
  will feel like typing with oven mitts.
- 2P: second pad, simultaneous planning, screen shows both cursors;
  or hot-seat with hidden planning (pass the pad, other player looks
  away / screen blanks own states). Simultaneous is better and the
  hardware does it for free.
- 1P: no real AI in Toribash either (single player is sandbox, you
  control both). Ship sandbox + scripted Uke (preset move sequences per
  mode) + replay challenges. A search-based AI is a research project,
  not a launch feature; the joint space is 4^20.

## 6. Toolchain

- SGDK (Stephane-D/SGDK), C on m68k-elf-gcc, rescomp for assets.
  MIT licensed. This is a from-scratch homebrew, unlike the Rings of
  Power disassembly work, so no ROM patching, no checksum games.
- Local state checked 2026-12-16: no SGDK, no m68k gcc, no BlastEm,
  no Docker, no Java on this VM. Setup is step zero: SGDK needs
  m68k-elf-gcc + Java (rescomp). Routes: MarsDev (builds toolchain),
  doragasu docker image (needs Docker), or native packages.
  Emulator for verification: BlastEm (accurate) headless screenshots,
  same verification habit as RoP: build, run, screenshot, measure.
- Physics core written platform-clean (fixed point, no SGDK calls) so
  it compiles on host for tests: drop test, stand test, punch test,
  determinism test (same inputs, same hash). Host oracle first,
  then ROM. This matches how the RoP work is verified.

## 7. Milestones

0. Toolchain: SGDK builds hello ROM, BlastEm runs it headless, screenshot.
1. Spike: one ball-man, gravity, ground, hold/relax, cursor selects
   joints, contract/extend moves a limb. 3D points, fixed camera.
   Decision gate: depth readability, scanline count, physics cost.
2. Two fighters, turn loop, ghost preview, lock-in, playback.
3. Contact, damage score, DQ, dojo ring, mode presets.
4. Grab, dismemberment, blood (sprite budget permitting).
5. Menus, 2P, sandbox, scripted Uke, replays, sound (YM2612 thumps,
   PSG UI), title screen.
6. Polish: poses/presets, tutorial moves, belt progression vs scripted
   opponents if wanted.

## 8. Open questions for Dayset

- 3D faithful (A) or 2D plane (B), or spike A and decide from pixels?
- Name: Toribash is Hampus Soderstrom / Nabi Studios IP. A fan port
  under that name is a takedown risk if published; a Toribash-like
  under a new name is safe. Repo name should probably be the safe one.
- 1P scope: sandbox + scripted Uke enough, or is an AI opponent a
  must-have? (This is the single biggest scope fork.)
- 6-button pad assumed, or must it work on 3-button?
- Blood and dismemberment in from the start, or clean sport version?

## Sources

- Toribash joints/states/turns/DQ: NeoGAF official thread summary;
  Toribash replay file spec (joint IDs 0-19); ToribashGA paper
  (20 joints x 4 states + 2 hands).
- Ballz 3D: Wikipedia (PF.Magic 1994, spheres chosen to save processor
  power, same from any angle, easy in code; tech reused in Petz).
- Batman & Robin Genesis: Clockwork Tortoise, sprite scaling/rotation
  illusions and multi-part bosses on stock hardware (classic-games.net
  review; walkthrough boss descriptions). Exact sphere-boss
  identification not pinned from text sources; technique is the same
  pre-rendered sprite approach either way.
- Hardware: Genesis Technical Overview (80 sprites, 20/scanline,
  64 KB VRAM); SGDK docs/skills (fix16/fix32, no floats, DMA budget).
- Physics: Jakobsen 2001 Verlet ragdoll, via mysimulator.uk and
  gamedevksa summaries.

## 9. Addendum: Batman & Robin sphere arm, from Coding Secrets transcript

Dayset supplied a transcript of Jon Burton (Coding Secrets) breaking
down The Adventures of Batman & Robin on Genesis. The sphere effect,
timestamp about 02:57:

- About 20 spheres form the arm. Spheres need no rotation shown.
- Roughly 4 sizes of orange sphere and 2 of black, probably about 16
  size frames per sphere stored in memory, drawn as sprites.
- Possibly one sphere size animation shared across colors via two
  palettes, with palette values updated live each frame to darken the
  arm as it swings into the background and lighten it coming forward.
- The rest is maths for the arm movement. Same effect seen years
  earlier in an Amiga demo, slower there for lack of sprite hardware.

Other tricks in the same video, relevant to our arena:

- Perspective floor and buildings: one background image, per-scanline
  horizontal scroll via H-interrupts, pre-skewed repeating texture so
  the skew wraps seamlessly. Cheap, no polygons.
- Rotation illusion: per-line H scroll plus V scroll in 16 px strips.
- Squash and stretch: H-interrupts skipping or doubling lines.

### What this changes for SegaBash

Rendering was never "full 3D". There are three separate choices:

1. Simulation: 3D points or 2D plane. Still open, spike decides.
2. Rendering: sphere sprites at pre-rendered sizes, depth picks size
   and draw order. Settled, this is the Ballz and Batman technique.
   Polygon rendering is not on the table at any point.
3. Arena presentation: raster tricks. A line-scroll skewed dojo floor
   sells depth for almost no CPU, whichever simulation wins.

Palette caution: live palette darkening works when one arm owns a
palette. We have 4 palettes total and two fighters plus background
plus UI. Depth shading should be baked into tile variants (far balls
use darker color indices in the same palette), not live palette
updates, unless the arena and UI share one palette and each fighter
gets near and far palettes.

Even in the 2D simulation fallback, presentation can stay 2.5D:
far-side limbs smaller and darker, skewed perspective floor, shadow
blobs under fighters. That keeps most of the Ballz look with 2D
controls. The look difference between 2D and 3D simulation is then
mostly in the moves, not the rendering.

## 10. Decision 2026-12-16: simplified joints, fewer bigger balls

Dayset: skip exact hinge representation as long as it serves a purpose
and looks smoother, with fewer details on screen to draw.

Consequences, accepted as design direction:

- Ball joints stay. Bend amount is controlled, bend plane is whatever
  physics gives. No hinge-plane constraint work, no pec/chest/lumbar/
  glute exactness. The 14 stateful joints in the physics core are the
  moveset until playtesting says otherwise.
- Draw fewer, bigger balls. Physics keeps 21 points, rendering draws a
  subset (head, torso, pelvis, elbows, hands, knees, feet, plus
  shoulder and hip balls merged into torso width), about 13 to 16
  sprites per fighter instead of 25. That frees scanline budget,
  allows larger sphere sizes, and reads smoother at 320x224.
- Smoothness over detail: interpolate sprite positions between physics
  steps, depth picks ball size from a small pre-rendered set, far-side
  limbs darker. A clean readable silhouette beats anatomical detail.
