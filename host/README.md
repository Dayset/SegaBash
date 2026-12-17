# SegaBash host physics prototype

Platform-clean fixed-point Verlet ragdoll core, built and tested on
the host first. The core lives in `../src/physics.c` and
`../src/physics.h`, shared single source with the ROM; this
directory holds only the host test harness. Integer math only, no
floats, no malloc. Under SGDK it includes `types.h` instead of
`stdint.h` and uses a divs.w inline for 32/16 division.

## Build and run

```sh
cd host
make test       # builds ../src/physics.c with the test harness
./test_physics
```

Floats appear only in `test_physics.c`, for printing and angle
checks. The core has none; verify with
`grep -nE 'float|double' ../src/physics.c ../src/physics.h`
(only comments match).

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
- Joints are hinges with real direction (v4): contract / extend /
  hold / relax. Two constraints per joint. The angle actuator is a
  distance muscle between the points either side of the joint,
  target travelling at a per-joint rate, hold captures the bend.
  The bend plane keeps the child segment in the sagittal plane
  through the joint, perpendicular to the body lateral axis,
  estimated each step from the torso, so direction follows the
  body when it rotates or falls. Firm plane when driven or held,
  soft when relaxed. See docs/spike.md v4 for axis table, test
  degrees, and cost.
- Distance solve runs in 8.8 fixed point with 16-bit operands so
  the 68000 uses muls.w and divs.w. Positions stay 16.16. This
  took the ROM from under 1 to 12 pair-steps/s. See docs/spike.md.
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
  Hash `46bc7737`.
- Stand: hold all, 600 steps. Head 1.680 to 1.666 at 60 steps
  (upright, pass), but 0.110 at 600 steps with 7.6 units drift:
  long-run hold-all falls and walks sideways. Known limitation.
- Determinism: scripted joint changes over 240 steps, run twice,
  identical hash `6ca31d3a`. Pass.
- Contract: zero gravity, pinned torso, contract right knee and
  elbow for 90 steps. Knee 173.4 to 47.4 degrees, elbow 172.6 to
  42.9 degrees. Pass.
- Shoulder: contract left shoulder, elbow rises 0.133 units and
  pelvis-elbow distance opens 0.328 to 0.559. Pass.
- Performance: about 45,000 steps/s on host, about 22 us/step, one
  body, 552 constraint solves per step at host defaults
  (46 constraints x 3 passes x 4 substeps). ROM measured rate is
  12 pair-steps/s at 2 substeps x 1 iteration, see docs/spike.md.

## Honest limitations and stubs

- No balance feedback. Hold-all is an inverted pendulum and falls
  forward between 1 s and 10 s unattended. Turns are 10 to 20
  steps, so the tested 60 steps upright is 3 to 6 turns; the
  player is the balance loop, as in Toribash. If that feels bad in
  the spike, options are a wider stance, stronger ankle hold, or
  a small balance assist in hold state. Not decided.
- Hinges are simplified: positional plane projection plus a
  distance actuator. No torque, no angular momentum, shoulder and
  hip raise and lower in the sagittal plane only, no lateral
  pec or glute motion.
- Stubbed joints: chest twist, lumbar lateral, glutes, pecs. The
  14 implemented joints cover neck, abs, shoulder, elbow, wrist,
  hip, knee, ankle per side.
- No fighter-vs-fighter collision, grab, damage, or dismemberment
  yet. Sphere-vs-sphere between body parts is the planned route
  (research section 4); point radii already exist for it.
- Self-collision lite only: elbows, hands, knees and feet stay
  out of head, chest and pelvis spheres. Limbs can still cross
  each other.
- Ground is an infinite plane. Dojo ring and DQ checks are game
  logic on top of point contact flags, not physics.

## Wiring into the ROM

Done in the ROM spike, see docs/spike.md. The core is in `src/`,
the ROM draws 15 balls per fighter with depth sorting, pad joint
selection, turn playback with interpolation, and a boot benchmark.
Next physics work: ghost preview, fighter collision, and solver
cost cuts (constraint count, tiny-error skip) before collision
adds sphere pair checks.
