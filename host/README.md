# SegaBash host physics prototype

Platform-clean fixed-point Verlet ragdoll core, built and tested on
the host first. The same `physics.c` / `physics.h` should compile
unchanged under SGDK m68k gcc: integer math only, no floats, no
malloc, no headers beyond `stdint.h`. It lives in `host/` for now so
it does not collide with the SGDK hello ROM work in `src/`; moving it
to `src/physics.c` later is a file move plus a Makefile line.

## Build and run

```sh
cd host
make            # or: gcc -std=c99 -Wall -Wextra -O2 -o test_physics physics.c test_physics.c -lm
./test_physics
```

Floats appear only in `test_physics.c`, for printing and angle
checks. The core has none; verify with
`grep -nE 'float|double' physics.c physics.h` (only comments match).

## Design choices

- Number format: signed 16.16 fixed point in `int32_t`, 1 unit is
  about 1 metre, fighter about 1.8 units tall. 8.8 was rejected:
  gravity displacement per 1/60 s step is 0.0027 units, under one
  8.8 quantum. 16.16 makes it about 178 quanta. Cost is 64-bit
  intermediates inside `fx_mul` / `fx_div` / `fx_sqrt` only, which
  are library calls on the 68000. Acceptable for turn precompute;
  first optimisation target if profiling demands it.
- `fx_mul` rounds to nearest. A plain shift floors toward negative
  and biases thousands of solver corrections per step; measured
  effect was a standing body pitching backward and falling in under
  a second. This was the single biggest bug in the prototype.
- Body: 21 points (head, neck, chest, lumbar, pelvis, then
  shoulder/elbow/wrist/hand and hip/knee/ankle/foot per side),
  32 bone and brace constraints, 14 stateful joints. All topology
  is data tables in `physics.c`; rest lengths are measured from the
  standing pose at init.
- Joints: contract / extend / hold / relax. The muscle target is a
  target distance between the points either side of the joint,
  travelling at a per-joint rate; hold captures the current bend.
  The solve itself is a PBD hinge-angle constraint (gradient of
  cos(angle)), because a plain distance constraint acts as a
  slanted strut and pushes the torso sideways when standing.
  Relaxed joints enforce only min/max angle limits, as distances.
- Solver: Verlet integration, 4 substeps per 1/60 s step, 3
  relaxation passes per substep, inverse-mass weighting (heavy
  torso, light limbs), ground plane with per-point radius, no
  bounce, friction on contact points.
- Deterministic: fixed step, integer only, FNV-1a state hash over
  positions and previous positions, fed by shifts so it does not
  depend on platform endianness or struct layout. Replays and ghost
  preview can reuse this directly.

## Test results (host, gcc 13.3, -O2)

- Drop: relax all, drop 2 units, 300 steps. Head 3.680 to 0.110,
  min ground clearance 0.0000, all points bounded. Pass.
- Stand: hold all, 600 steps. Head 1.680 to 1.444 at 60 steps
  (upright, pass), but 0.110 at 600 steps: long-run hold-all falls
  forward. Known limitation, see below.
- Determinism: scripted joint changes over 240 steps, run twice,
  identical hash `dbe69874`. Pass.
- Contract: zero gravity, pinned torso, contract right knee and
  elbow for 90 steps. Knee 173.4 to 47.0 degrees, elbow 172.6 to
  44.3 degrees. Pass.
- Shoulder: contract left shoulder, elbow rises 0.136 units and
  pelvis-elbow distance opens 0.331 to 0.563. Pass, with the
  hinge-plane caveat below.
- Performance: about 18,300 steps/s on host, about 55 us/step, one body,
  552 constraint solves per step (46 constraints x 3 passes x
  4 substeps). Host number only; the 68000 will be far slower.
  The budget that matters is turn precompute: a 20-step turn for
  two bodies is 40 body-steps, which can spread over the planning
  and lock-in time instead of one frame.

## Honest limitations and stubs

- No balance feedback. Hold-all is an inverted pendulum and falls
  forward between 1 s and 10 s unattended. Turns are 10 to 20
  steps, so the tested 60 steps upright is 3 to 6 turns; the
  player is the balance loop, as in Toribash. If that feels bad in
  the spike, options are a wider stance, stronger ankle hold, or
  a small balance assist in hold state. Not decided.
- Muscles are ball joints, not hinges. They control bend amount,
  not bend plane. Measured: contracting a shoulder raises the arm
  sideways as much as forward. Hinge-plane constraints (axis per
  joint, derived from torso orientation) are the next physics step
  and are required before pec/chest/lumbar/glute joints make sense.
- Stubbed joints: chest twist, lumbar lateral, glutes, pecs. They
  need extra points or hinge axes. The 14 implemented joints cover
  neck, abs, shoulder, elbow, wrist, hip, knee, ankle per side.
- No fighter-vs-fighter collision, grab, damage, or dismemberment
  yet. Sphere-vs-sphere between body parts is the planned route
  (research section 4); point radii already exist for it.
- No self-collision. Limbs can pass through the torso.
- Ground is an infinite plane. Dojo ring and DQ checks are game
  logic on top of point contact flags, not physics.

## Wiring into the ROM (next steps)

1. Move `physics.c` / `physics.h` to `src/`, add to the SGDK build.
   No code changes expected; watch for 64-bit helper cost in
   `fx_mul` / `fx_div` / `fx_sqrt` and profile on BlastEm.
2. Projection: fixed camera at a slight angle. Screen x from world
   X and Z, screen y from world Y and Z, ball sprite size and draw
   order from depth. Point radius gives the base ball size per
   body part; depth picks the pre-rendered size frame.
3. One sprite per point (21 per fighter, 42 total) to start; add
   mid-limb fill balls only if the scanline budget allows.
4. Turn loop: planning with ghost (copy body struct, simulate
   ahead, draw ghost balls in a third palette or dithered), lock
   in, simulate the turn recording point positions per step, play
   back at 60 fps.
5. Joint selection UI on top of the joint table: cursor moves to
   nearest joint in D-pad direction, selected ball flashes.
