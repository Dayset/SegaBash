# Toribash alignment: running real moves in SegaBash physics

V7 research pass, 2026-12-17. Goal: find existing Toribash demos
and starter moves (shovel throw in sumo/aikido was the example),
run them in our engine, measure the difference, and prepare an
alignment ticket for Claude (docs/claude-alignment-issue.md).

Tool: host/rpl_run.c, samples in host/samples/. Run with
`make -C host samples`. ROM untouched. Host tests still pass.

## Sources

- RPL spec: https://forum.toribash.com/showpost.php?s=fb48b65a7d43ecf482d1cd3d9f6b2e04&p=11764662&postcount=1
  Joint IDs, state IDs, FRAME/JOINT/GRIP/POS/QAT/LINVEL/ANGVEL,
  NEWGAME fields, coordinate axes. Covers spec versions 10 and 12.
- Decap replay fragment: https://www.toribash.com/forum/showthread.php?t=27786
  Thread page is login-walled. FRAME 0 JOINT for both players,
  NEWGAME, and full POS 0 (21 triplets) were readable in the
  search-index snippet and are transcribed exactly in
  host/samples/decap-fragment.rpl. POS 1 was truncated in the
  snippet and is omitted, not fabricated. Later frames unknown.
- Shovel: https://forum.toribash.com/showthread.php?t=357471
  Grab both hands, lower shoulders; next turn raise shoulders
  and extend hips to rocket opponent up. Frontal shovel variant:
  abs extended, ankles extended, shoulders lowered,
  pecs/wrists/elbows contracted first frame, with grabs.
- Noobclap: contract both pecs, grab. Pro clap adds contract
  knees/elbows, lower shoulders. Community move guides.
- Basic kick: https://forum.toribash.com/showthread.php?t=6807
  Hold all, contract left hip, extend right ankle, contract
  right knee, extend right hip, space x4 (10-frame turns).
- Suplex opener: extend glutes, relax knees/hips, hold ankles,
  contract abs/elbows, extend pecs/wrists/neck, lower shoulders,
  hold lumbar/chest. Community move guides.

Guide-encoded samples are labelled as such in their file headers.
Only the decap fragment is a real replay, and only frame 0 of it.

## Assumptions, stated plainly

- 1 Toribash frame = 1 SegaBash physics step (1/60 s), 1:1.
  Toribash turnframes run as that many steps, even though
  SegaBash game turns are 5 steps. If a Toribash frame is not
  1/60 s, every rate comparison below scales by that factor.
- Solver config matches ROM: 4 substeps x 1 iteration.
- Two bodies when JOINT 1 appears, player 1 rotated 180 degrees
  yaw at the engage distance. No fighter collision, no grab:
  bodies pass through each other. GRIP events are counted.
- Gravity from NEWGAME is parsed and reported, not applied.
  Our gravity stays 9.8 units/s^2.
- Aikido-style settings in shovel/suplex samples (turnframes 20,
  engagedistance 80, gravity -30) are assumed, not verified
  from the guides.

## Joint map, 20 vs 18

| Toribash ID | Joint | SegaBash | Axis / plane |
|---|---|---|---|
| 0 | neck | SB_J_NECK | lateral, sagittal bend |
| 1 | chest | MISSING | torso rotation (yaw) |
| 2 | lumbar | MISSING | torso rotation (yaw) |
| 3 | abs | SB_J_ABS | lateral, sagittal bend |
| 4 | R pec | SB_J_R_PEC | facing, frontal adduct |
| 5 | R shoulder | SB_J_R_SHOULDER | lateral, raise/lower |
| 6 | R elbow | SB_J_R_ELBOW | lateral, sagittal fold |
| 7 | L pec | SB_J_L_PEC | facing, frontal adduct |
| 8 | L shoulder | SB_J_L_SHOULDER | lateral, raise/lower |
| 9 | L elbow | SB_J_L_ELBOW | lateral, sagittal fold |
| 10 | R wrist | SB_J_R_WRIST | lateral, sagittal flex |
| 11 | L wrist | SB_J_L_WRIST | lateral, sagittal flex |
| 12 | R glute | SB_J_R_GLUTE | facing, frontal adduct |
| 13 | L glute | SB_J_L_GLUTE | facing, frontal adduct |
| 14 | R hip | SB_J_R_HIP | lateral, raise/lower |
| 15 | L hip | SB_J_L_HIP | lateral, raise/lower |
| 16 | R knee | SB_J_R_KNEE | lateral, sagittal fold |
| 17 | L knee | SB_J_L_KNEE | lateral, sagittal fold |
| 18 | R ankle | SB_J_R_ANKLE | lateral, sagittal flex |
| 19 | L ankle | SB_J_L_ANKLE | lateral, sagittal flex |

Unmapped commands counted per sample run: decap chest 2 lumbar 2
(both players frame 0, chest was contract, the rest hold),
shovel chest 3 lumbar 3, noobclap 2 and 2, basic kick 1 and 1,
suplex 2 and 2. In real replays chest/lumbar rotate commands
will be common in any spinning move; here they were mostly hold.

## State semantics

RPL states: 1 extend / right rotate / right bend, 2 contract /
left rotate / left bend, 3 hold, 4 relax.

Direction agreement checked against guides:

- Shoulder: Toribash extend = lower arm, contract = raise.
  Ours: contract raises (elbow away from pelvis), extend lowers.
  Same.
- Pec: contract adducts across chest, extend abducts. Same.
- Elbow, knee: contract folds. Same.
- Hip: contract raises thigh forward, extend lowers/back. Same
  direction, very different strength (see basic kick).
- Glute: contract adducts leg, extend abducts. Same.
- Abs: contract leans forward, extend leans back. Same.
- Ankle: extend points toes down, contract lifts toes. Same.
- Chest/lumbar: rotate torso left/right (yaw). Missing in ours.
  This is the big one for spinning strikes and throws: no torso
  twist means no rotational power chain.
- Hold: Toribash hold is a stiff joint servo. Ours captures the
  current distance target and bend plane, partner-aware for
  shoulder/pec and hip/glute pairs. Measured below: hold-all
  still drifts.
- Relax: Toribash relax is a loose joint under gravity and
  momentum. Ours applies no muscle, only angle limits, plus a
  soft bend plane. Closest of the four states, probably.

## Geometry ground truth from POS

Decap frame 0 POS 0, Tori in T-pose. Axes per spec, from Tori
perspective: +X left, +Y backwards away from Uke, +Z up. Values
confirm it: hands at x -0.35 and 2.35 (span 2.70, arms straight
out sideways), head z 2.59, feet z 0.04, body centre x 1.00,
Tori y about 0.45, Uke head y -0.60, so engage distance 100
matches head-centre separation 1.00. Engagedistance units are
0.01 world units.

POS triplets are rigid body part centres, not joint points, in
spec order: Head, Breast, Chest, Stomach, Thorax, Right Pecs,
Right Biceps, Right Triceps, Left Pecs, Left Biceps, Left
Triceps, Right Hand, Left Hand, Right Butt, Left Butt, Right
Thigh, Left Thigh, Left Leg, Right Leg, Right Foot, Left Foot.
Note Left Leg before Right Leg; fragment values confirm it.

Centre spacings vs our init pose point distances, from
`rpl_run samples/decap-fragment.rpl`:

| Segment | Toribash | SegaBash |
|---|---|---|
| head to breast/neck | 0.453 | 0.160 |
| breast/neck to chest | 0.250 | 0.141 |
| chest to stomach/lumbar | 0.206 | 0.180 |
| stomach/lumbar to thorax/pelvis | 0.206 | 0.160 |
| shoulder width (pecs) | 0.500 | 0.457 |
| R pec/shoulder to biceps/elbow | 0.335 | 0.293 |
| R biceps/elbow to triceps/wrist | 0.400 | 0.188 |
| R triceps/wrist to hand | 0.403 | 0.102 |
| hand span (T-pose vs guard) | 2.700 | 0.504 |
| butt/hip width | 0.400 | 0.238 |
| R butt/hip to thigh/knee | 0.350 | 0.438 |
| R thigh/knee to leg/ankle | 0.600 | 0.465 |
| R leg/ankle to foot | 0.412 | 0.152 |
| foot stance width | 0.400 | 0.523 |
| head centre height | 2.590 | 1.620 |
| pelvis/thorax height | 1.490 | 0.980 |
| foot centre height | 0.040 | 0.050 |

Read with care: part centres are not joints, and our start pose
is a crouched guard, theirs is a straight T-pose. Still, the
proportion story is clear after normalising by head height
(Toribash 2.59, ours 1.62, scale factor 1.60):

- Arm chain pec to hand: Toribash 1.138 (0.44 of head height),
  ours shoulder to hand 0.583 (0.36). Our arms are short,
  forearm and hand worst: elbow to hand centre spacing
  Toribash 0.803, ours elbow to hand points 0.290.
- Leg chain butt to foot: Toribash 1.362 (0.53), ours hip to
  foot 1.055 (0.65). Our legs are long relative to the body,
  and the split differs: our thigh is long (0.438 vs 0.350),
  shin short (0.465 vs 0.600).
- Torso head to thorax: Toribash 1.115 (0.43), ours head to
  pelvis 0.641 (0.40). Closest match.
- Hip width: Toribash 0.400, ours 0.238. Our stance is narrow
  at the hips, wide at the feet (0.523 vs 0.400) because the
  guard pose staggers legs front/back.
- Start pose itself is a difference, not just proportions:
  Toribash moves are authored from T-pose, arms straight out,
  legs straight down. Our guard pose starts hands up in front,
  elbows bent, legs staggered, crouched. Every guide move
  below is distorted by that before physics even runs.

## Move results

All runs: `make -C host samples`. Standing means head y over
1.0 and over pelvis + 0.3 at end. Hashes are body state hashes.

### Decap fragment, frame 0 plus 10 steps

Real commands: neck hold, chest contract (unmapped), abs
contract, R pec contract, R elbow contract, L pec extend,
ankles contract, rest hold. Uke hold all.

Ours: both standing. Tori head 1.620 to 1.602, pelvis 0.980 to
0.974, yaw change -1.4 deg, hash 48356060. R hand barely moves
(dy +0.004), L hand drops 0.118. No decap, obviously: 10 steps,
no collision, opponent 1.0 away, chest rotation missing.
Value of this sample is geometry, not outcome.

### Shovel, 2 turns of 20 steps

Expected: hands go low and grab opponent hands turn 1, then
raise shoulders and extend hips turn 2 to lift opponent.

Ours player 0: standing, head 1.578, pelvis 0.939, yaw -9.1
deg, hash 4e9553a1. Hand height: start R 1.400 L 1.340, frame
20 R 1.382 L 1.333 (barely lower, minimum during turn 1 was
1.281), frame 40 R 1.531 L 1.472 (raised above start). Hand
gap 0.504 to 0.250 to 0.309. Feet slid sideways z +0.20 and
+0.25 on hip extend.

Verdict: turn 2 lift direction is right, hands end above start.
Turn 1 lowering mostly fails: from guard pose, elbow contract
keeps hands up while shoulder extend tries to lower them, and
hands start already in front of the chest instead of out in
T-pose where lowering has somewhere to go. No grab, no
collision, so opponent lift is untestable. Opponent hold-all
drifted yaw -15.2 deg in 40 steps, see hold drift below.

### Noobclap, 10 steps plus 10 hold

Expected: pecs contract, hands meet in front and grab, within
one 10-frame turn, from T-pose hand span 2.70.

Ours: standing, head 1.589, hash 53884a1a. Hand gap start
0.504 (guard pose, already close), frame 10 gap 0.414, frame
20 gap 0.336. Hands do not meet.

Verdict: pec direction is right, rate is wrong. Pec muscle
target travels 14 permille per step toward contract at 620
permille of neutral, so full travel needs about 27 steps.
Toribash clap closes in 10 frames from a far wider span.
Muscle rate, and probably strength, is roughly 3x too slow
for this move, under the 1:1 frame assumption.

### Basic kick, 40 steps

Expected: kicking foot swings forward and up over 4 turns.

Ours: standing by the loose definition, head 1.373, pelvis
0.735, yaw -37.9 deg, hash 99a5a26b. R foot max height 0.090,
never leaves the ground. R foot displacement dx +0.076 forward,
dz +0.396 sideways. R knee folded to 73.2 deg, L hip angle
96.2 deg, body crouched and rotated instead of kicking.

Verdict: fails. Hip extend target (1030 permille) is too weak
to swing the leg, knee contract folds the shin under the body,
support hip contract crouches the whole figure, and the foot
travels sideways, not forward. This is the clearest
muscle-strength and start-pose mismatch of the five.

### Suplex opener, 20 steps

Expected: crouch under opponent, arms wrapped, ready to lift
backwards. Chest/lumbar hold, so unmapped commands are inert
here.

Ours: standing, head 1.386, pelvis 0.773, yaw +0.7 deg, hash
6ec91cac. Hands drop dy -0.317 and -0.230, elbows fold to 45.3
and 29.1 deg, knees relax-fold to 88.9 and 110.8 deg, feet
spread on glute extend. No grab, no opponent contact.

Verdict: closest of the five. Crouch, wrap and spread all read
correctly. The lift itself needs grab and collision.

## Cross-cutting differences

1. Start pose. T-pose straight limbs vs crouched guard. Every
   authored Toribash move assumes T-pose. Alignment option:
   add a Toribash-style T-pose init for replay/move testing,
   keep guard pose for the game, or change game start pose.
   Decision needed from Dayset, see issue draft.
2. Proportions. Arms short (especially forearm/hand), legs
   long, thigh/shin split inverted, hips narrow. Table above.
3. Muscle rate and strength. Noobclap needs about 3x pec rate.
   Basic kick needs far stronger hip extend. Our rates are
   permille of neutral distance per step, tuned for readability
   at 5-step turns, not for Toribash timing.
4. Gravity and turn length. Classic: turnframes 10, gravity
   absent in old NEWGAME, assumed -9.82, close to ours. Aikido
   style assumed gravity -30, about 3x ours, turnframes 20.
   Our game turns are 5 steps. A Toribash turn is 2 to 4 of
   ours, and aikido gravity would make bodies fall and settle
   much faster. Mode presets should carry gravity and turn
   length together, as Toribash mods do.
5. Engage distance. Toribash classic 100 = 1.00 head-centre
   separation, aikido assumed 80 = 0.80. Our ROM fighters start
   1.6 apart (translate -800/+800 milli). At Toribash spacing,
   hands can almost touch at spawn; at ours, nobody can reach
   anybody, which kills grab moves before they start.
6. Missing chest/lumbar rotation. No torso twist, no spin
   power. Counted unmapped in every sample.
7. Missing collision and grab. Shovel, suplex and clap are
   grab moves. Without hand-to-body grab constraints and
   fighter collision, outcomes cannot match, only trajectories
   of the acting body can be compared.
8. Hold drift. Hold-all opponent yaw drifted -3.3 deg in 10
   steps, -12.5 deg in 20, -15.2 deg in 40, hands dropping
   0.1 to 0.2. Toribash hold-all Uke stays put. Our balance
   drift and soft hold will distort any long replay.
9. Mirrored-body frame bug, found by this tool. Player 1
   rotated 180 degrees with bend-plane offsets captured against
   the stale unrotated frame: hold-all hands dropped 0.25 in
   20 steps. Fixed in rpl_run by setting frame_fwd/frame_lat
   after rotation. src/main.c mirrors the blue fighter (x flip
   only) and calls set_all HOLD with a stale frame, so pec and
   glute plane offsets for blue are likely wrong-signed in the
   ROM today. Flagged for Claude, not fixed here (ROM untouched
   in this pass).
10. Damage, dismemberment, DQ, dojo: absent, out of scope for
    trajectory alignment, needed for match outcomes.

## What aligning would require, priority order

Each item with a measurable acceptance test using rpl_run.

1. T-pose init option plus proportion pass. Acceptance: POS
   geometry table centre spacings within 15 percent after
   normalising by head height, arm chain and leg chain within
   10 percent, hand span in T-pose at least 2.2 at Toribash
   scale or equivalent ratio.
2. Muscle rate and strength retune per joint. Acceptance:
   noobclap hand gap under 0.15 by frame 10 from T-pose;
   shovel hand height drops at least 0.35 by frame 20 and
   rises at least 0.35 above that low by frame 40; basic kick
   R foot max height over 0.5 and forward displacement over
   0.4 by frame 40, body still standing.
3. Chest and lumbar rotation joints. Acceptance: chest
   contract/extend yaws shoulders relative to pelvis by a
   measured angle in host test, direction tests still pass,
   unmapped count in samples drops to zero.
4. Hold stiffness and balance. Acceptance: hold-all body yaw
   drift under 2 deg and hand drop under 0.05 over 40 steps,
   both facings.
5. Engage spacing and mode presets: gravity and turnframes
   per mode (classic 10 / -9.82, aikido 20 / -30 assumed,
   verify), spawn separation 1.0 classic. Acceptance: shovel
   hands reach opponent hand positions within 0.2 at frame 20
   in two-body run.
6. Fighter collision, then grab. Acceptance: shovel turn 2
   lifts opponent pelvis at least 0.2 above start by frame 40
   with grab on, and does not without grab.
7. Mirrored-body frame fix in ROM. Acceptance: blue hold-all
   in ROM or host equivalent matches red hold-all drift within
   measurement noise.

Open questions for Dayset and Claude are in the issue draft:
T-pose vs guard start, chest/lumbar implementation approach,
grab scope, and whether 1 Toribash frame = 1 step is the right
time base or whether rates should be tuned to turn outcomes
instead.
