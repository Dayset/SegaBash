# Issue draft for Claude: align SegaBash model to Toribash reference

Parent files this on GitHub. Draft body below the line.

---

## Problem

SegaBash joints now bend in body-relative planes (v4) and pecs
and glutes exist (v6, 18 of Toribash's 20 joints), but real
Toribash moves run in our engine do not produce Toribash
outcomes. V7 measured this instead of guessing: host/rpl_run.c
parses .rpl replays and guide-encoded moves, maps Toribash
joint IDs and states to our 18 joints, steps the shared physics
core at ROM solver config (4 substeps x 1 iteration), and
reports trajectories, angles, hashes, unmapped commands and
POS geometry. Full evidence: docs/toribash-alignment.md.
Samples: host/samples/. Run: `make -C host samples`.

Headline results, 1 Toribash frame = 1 SegaBash step assumed:

- Noobclap (contract pecs, grab): hand gap 0.504 to 0.414 in
  10 steps, 0.336 in 20. Hands never meet. Pec muscle rate
  about 3x too slow (full contract travel needs about 27 steps).
- Shovel (lower shoulders and grab, then raise shoulders and
  extend hips): hands barely lower turn 1 (R hand y 1.400 to
  1.382 at frame 20, min 1.281), rise correctly turn 2 to
  1.531 at frame 40. No grab or collision, so no lift.
- Basic kick (contract L hip, extend R ankle, contract R knee,
  extend R hip, 40 steps): R foot max height 0.090, never
  leaves ground, moves sideways dz +0.396 instead of forward
  dx +0.076, body crouches (pelvis 0.980 to 0.735) and yaws
  -37.9 deg. Kick fails outright.
- Suplex opener: closest match. Crouch, elbow wrap and glute
  spread all read correctly in 20 steps. Lift needs grab.
- Decap replay fragment frame 0 (real POS ground truth):
  Toribash T-pose head centre height 2.59, hand span 2.70,
  arm chain 1.138, leg chain 1.362. Ours guard pose head 1.62,
  arm chain 0.583, leg chain 1.055. Normalised by head height
  our arms are short (0.36 vs 0.44), legs long (0.65 vs 0.53),
  forearm/hand and shin especially short, hips narrow.

Root differences, measured: start pose (T-pose vs crouched
guard), proportions, muscle rate and strength, gravity and
turn length per mode (classic turnframes 10 gravity about
-9.82; aikido assumed 20 and -30, verify), engage spacing
(Toribash classic 1.00 head-centre separation, our ROM 1.6),
missing chest/lumbar torso rotation, missing fighter collision
and grab, hold-all drift (yaw -15.2 deg in 40 steps, hands
drop 0.1 to 0.2; Toribash hold-all stays put).

Also found: mirrored-body bend-plane bug. Rotating player 1
180 degrees and capturing HOLD plane offsets against the stale
frame dropped hold-all hands 0.25 in 20 steps. Fixed in
rpl_run. src/main.c mirrors blue (x flip) and calls set_all
HOLD with stale frame, so blue pec/glute plane offsets are
likely wrong-signed in ROM. Please verify and fix.

## Ask

Align the model to the Toribash reference in priority order,
measuring with rpl_run after each step. Coordinate with
optimisation issue #1 (rotation stutter) on src/main.c and
physics rate: alignment must not make ROM physics slower than
the current 7 pair-steps/s without reporting the trade.

1. T-pose init option and proportion pass (arm, forearm, shin,
   hip width). Keep guard pose available if Dayset wants it
   for the game; replay alignment needs T-pose.
2. Muscle rate and strength retune per joint.
3. Chest and lumbar rotation joints (torso yaw), table-driven
   like existing hinge axes if possible.
4. Hold stiffness and balance drift.
5. Mode presets: gravity, turnframes, engage spacing together
   (classic, aikido/sumo at minimum). Verify aikido settings
   from a citable source, our -30 and 80 are assumptions.
6. Fighter collision, then grab (hand to body part constraint).
7. Mirrored-body frame fix in ROM.

## Acceptance criteria

- POS geometry: centre spacings within 15 percent of Toribash
  after normalising by head height; arm and leg chains within
  10 percent. Report the table from rpl_run.
- Noobclap from T-pose: hand gap under 0.15 by frame 10.
- Shovel: hand height drops at least 0.35 by frame 20, rises
  at least 0.35 above that low by frame 40; with collision and
  grab, opponent pelvis lifts at least 0.2 by frame 40, and
  does not lift with grab off.
- Basic kick: R foot max height over 0.5, forward displacement
  over 0.4 by frame 40, body standing at end.
- Suplex opener still crouches and wraps (head and pelvis
  heights reported), no regression.
- Chest/lumbar: host test shows shoulder line yaws relative to
  pelvis under chest contract/extend, measured in degrees;
  unmapped joint count in samples is zero.
- Hold-all: yaw drift under 2 deg, hand drop under 0.05 over
  40 steps, both facings, red and blue equivalent.
- Host tests pass (`make -C host test`), direction and lateral
  tests still pass, hashes reported if changed.
- ROM clean build, MD5, profile HUD numbers, screenshots.
  Physics rate reported against current 7 pair-steps/s.
- Docs updated: docs/toribash-alignment.md results table
  re-run, docs/spike.md section. No long dashes (project rule).

## Constraints

- Fixed point only in src/physics.c, deterministic, 16-bit fast
  paths where possible, odd-address word load trap applies
  (see v4 notes in docs/spike.md).
- Simplified joints decision stands: purpose and smoothness
  over exact hinge representation, but direction must stay
  principled and body-relative.
- Replay format: 18 joints is 5 bytes per fighter per turn;
  adding chest/lumbar makes 20 joints, still 5 bytes. Update
  docs/plan.md if joint count changes.
- Do not ship under Toribash name or assets. Reference data is
  for measurement only.

## Open questions

- Start pose for the game: T-pose like Toribash, guard pose
  like now, or T-pose for replay alignment and guard for play?
  Dayset decision.
- Chest/lumbar implementation: yaw plane constraint on
  shoulder/hip lines, distance-muscle pairs (diagonal braces
  with travelling targets), or another cheap approach?
- Grab scope: hand to nearest opponent point, hand to specific
  part, both hands independent, release rules, DQ interaction?
- Time base: is 1 Toribash frame = 1 SegaBash step right, or
  should muscle rates be tuned to turn outcomes (clap closes
  in one turn) regardless of frame duration?
- Aikido/sumo exact settings (turnframes, gravity, engage
  distance, dojo) from a citable source.

## Context

- Evidence: docs/toribash-alignment.md
- Tool and samples: host/rpl_run.c, host/samples/*.rpl
  (decap fragment is real frame 0 only; shovel, noobclap,
  basic kick, suplex are guide-encoded and labelled)
- RPL spec: https://forum.toribash.com/showpost.php?s=fb48b65a7d43ecf482d1cd3d9f6b2e04&p=11764662&postcount=1
- Shovel guide: https://forum.toribash.com/showthread.php?t=357471
- Basic kick: https://forum.toribash.com/showthread.php?t=6807
- Code: src/physics.c, src/physics.h, src/main.c
- Related: issue #1 optimisation, rotation stutter.
