# Toribash warrior reference measurements

V14 research, 2026-12-17. Measurements and description only, no
reference image files are stored in this repo. SegaBash is a fan
project with no Toribash assets or branding; Tori and Uke are named
here only as the alignment reference Dayset asked for.

## Sources

- Kenpo mod definition, forum.toribash.com, full body and joint
  positions, sides and joint radii for both players:
  https://forum.toribash.com/showthread.php?s=ecb955c74861115bece254fcf22364c0&t=591336
  This is a community mod, not the stock definition. Most values
  match the stock T-pose POS data in docs/toribash-alignment.md
  (head centre, hand span, hip width, foot spacing), so it is used
  as the dimension source and cross-checked against POS. Values the
  mod overrides (ankle strength, wrist strength, thresholds) are
  not used.
- Replay file specification, POS part order and joint IDs:
  https://forum.toribash.com/showpost.php?s=fb48b65a7d43ecf482d1cd3d9f6b2e04&p=11764662&postcount=1
- Joint guide with pictures, joint names and directions:
  https://forum.toribash.com/showthread.php?t=4459
- Toribash overview, mannequin figures, joint list:
  https://en.wikipedia.org/wiki/Toribash
- ToriLLE paper, 21 body parts, 20 joints, joint spheres visible
  in figures: https://ar5iv.labs.arxiv.org/html/1807.10110

## What the warrior looks like

Blocky rigid segments (boxes and cylinders) joined by large
spherical joint balls. Head is a sphere on a short neck. Torso is
a stack: breast cylinder, chest block, stomach block, thorax and
butt blocks, with two round pec blocks on the chest front. Arms
are thick upper arm boxes, thinner forearm boxes, block hands.
Legs are thick thigh cylinders, thinner shin cylinders, long flat
block feet. Joint spheres at shoulder, pec, glute, hip and knee
are large, close to head size at the shoulder. Spawn pose is a
straight T-pose: arms horizontal sideways, legs straight down,
feet flat and parallel, everything left/right symmetric.

Our all-balls rendering cannot copy boxes, so alignment means:
same segment lengths, same widths, same joint ball diameters
relative to height, balls placed on the segment axes at the same
stations, no lateral offsets that the reference does not have.

## Reference dimensions, Toribash units

Coordinates from the mod definition: x lateral (body centre 1.00),
y depth (front is low y), z up. Heights are part or joint centres.

| Part | Centre height z | Size |
|---|---|---|
| Head | 2.65 | sphere radius 0.19, diameter 0.38 |
| Neck joint | 2.50 | radius 0.10 |
| Breast | 2.20 | cylinder, width 0.40, depth 0.17 |
| Pec bodies | 2.18, x offset +-0.24 | 0.20 x 0.15 x 0.25 |
| Pec joints | 2.20, x offset +-0.15 | radius 0.17 |
| Shoulder joints | 2.30, x offset +-0.35 | radius 0.19 |
| Chest joint | 2.05 | radius 0.17 |
| Chest body | 1.94 | block |
| Lumbar joint | 1.85 | radius not stated in mod |
| Stomach | 1.73 | 0.40 x 0.15 x 0.20 |
| Glute joints | 1.51, x offset +-0.10, back | radius 0.17 |
| Hip joints | 1.40, x offset +-0.21 | radius 0.18 |
| Knee joints | 0.80, x offset +-0.20 | radius 0.15 |
| Ankle joints | 0.25, x offset +-0.20 | radius not stated in mod |
| Feet | 0.10, x offset +-0.20 | 0.20 x 0.50 x 0.09 |

Arm chain, T-pose, lateral distance from centre: shoulder 0.35,
elbow about 0.65 (biceps centre 0.55, length 0.45; triceps centre
0.95, length 0.40), wrist 1.20, hand centre 1.35. Segment lengths:
upper arm 0.30, forearm 0.55, wrist to hand centre 0.15. Thickness:
upper arm 0.20, forearm 0.12, hand 0.22. Hand span centre to centre
2.70, matches POS.

Leg chain: hip height 1.40, knee 0.80, ankle 0.25, foot centre
0.10 and 0.15 forward of ankle. Segment lengths: thigh 0.60, shin
0.55, ankle to foot centre 0.21 diagonal. Thickness: thigh cylinder
radius 0.13, shin radius 0.12, foot width 0.20, foot length 0.50.

Total height: head top 2.84, foot bottom about 0.055, total 2.785.
Head diameter is 13.6 percent of total height. Shoulder joint
diameter equals head diameter. Hip joint diameter 0.36 is 12.9
percent of height, knee 0.30 is 10.8 percent, pec and glute 0.34
is 12.2 percent, neck 0.20 is 7.2 percent, wrist 0.18 is 6.5
percent. Elbow and ankle radii are not stated in the mod source;
elbow is estimated 0.13 and ankle 0.11 from segment thickness in
reference pictures, labelled estimates wherever used.

Torso stack heights as percent of total height: head centre 95,
neck 90, shoulder 83, breast and pecs 79, chest joint 74, stomach
62, glute 54, hip 50, knee 29, ankle 9, foot centre 4.

Widths: shoulder joints 0.70 apart (25 percent of height), pec
bodies 0.48, hip joints 0.42, knees, ankles and feet 0.40, torso
blocks 0.40 wide.

## Scale chosen for SegaBash

Scale 0.625: total height 1.741 units, head centre 1.656, close to
the v13 head height 1.640 so camera framing and gravity feel carry
over. Every reference dimension above times 0.625 is the v14
target. Deviations forced by physics or sprite limits are named
in docs/spike.md v14, not hidden.
