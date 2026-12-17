# SegaBash technical audit and prioritized roadmap

Date: 2026-12-17
Repository: Dayset/SegaBash
Baseline: v14 physics and v13 rendering changes documented in docs/spike.md; README still reports v11.

## Executive summary

SegaBash is a turn-based ragdoll sandbox for the Sega Genesis / Mega Drive, built with SGDK and a shared fixed-point Verlet solver. Preserve the detailed 67-ball fighter and current single-fighter scope. Prioritize hardware correctness, deterministic arithmetic and regression testing before adding combat features.

## Baseline

Reported BlastEm measurements, not independently reproduced:

| Metric | v14 |
|---|---:|
| Planning rotation | 29 FPS |
| Attract (clap phase) | 17 FPS |
| Physics throughput | 8 single-body steps/s |
| Sprites | 75/80 |
| Scanline counts (side/angled/front/back) | 24/25/29/24, limit 20 |
| Free tiles in current allocation | 7 |

The front scanline count exceeds the limit by 45%. Enforce both sprite count and sprite pixel-width budgets, preserving critical joints and silhouette. Seven tiles represent 224 bytes in the current allocation, not necessarily all available VRAM.

## Rendering

Source: src/main.c. The renderer uses visual rig alignment, camera projection, 67 balls, overlays, depth sorting, skeleton line rasterization and VBlank delivery. Profile each phase independently before changing it. Cache camera-independent rig calculations while preserving smoothing behavior. Evaluate scanline-aware selection of decorative spheres, stable visibility priorities, size hysteresis, incremental sorting and tile deduplication. Measure actual delivered frames, not only queued sprite tables. Target 60 FPS planning; document the measured ceiling if unattainable. Keep line and sprite projections synchronized. Adaptive detail is a proposal, not an approved replacement of the full model.

## Physics

Sources: src/physics.c, src/physics.h, docs/toribash-alignment.md. The shared solver uses signed 16.16 fixed point, 21 points, 18 joints, four joint states and nominal 1/60 s steps. Chest/lumbar rotation, opponent collision and grabbing remain missing.

| Movement | v13 | v14 |
|---|---:|---:|
| Attract kick height | 0.632 | 0.327 |
| Basic kick height | 0.575 | 0.345 |
| Jump rise | 0.086 | 0.070 |
| Attract clap hand gap (lower is better) | 0.219 | 0.043 |

Retain v14 proportions and retune muscles and move sequences. Improve HOLD stability and validate both facings. Reference replay coverage is limited: the decap fragment contains real frame-zero data, while other samples are guide-encoded. Do not claim exact Toribash equivalence.

### Arithmetic correctness

Signed left shifts of potentially negative values in fx_mul and fx_div are undefined in C99: `cross << 8`, `div32_16(a, b16) << 8`, and `((int64_t)a << 16)`. Audit these and related macros, overflow boundaries, narrowing, rounding and signed right shifts. Replace unsafe operations with range-checked defined equivalents, add boundary and randomized tests, run UBSan, compare host and target hashes, and benchmark the ROM. Avoid silently changing rounding or solver behavior.

## Timing and gameplay

Five steps represent 83.3 ms simulated time. At eight steps/s, computation alone takes 625 ms. Consider separating turn computation from presentation; six snapshots of 21 points with three 32-bit coordinates need 1512 bytes per fighter, excluding metadata. Verify RAM budget and latency before adoption. Test input responsiveness, final-step interpolation and PAL/NTSC timing. Add joint groups, presets and previews after the core is stable.

## Architecture

src/main.c is approximately 81 KB of source and combines input, camera, visual rig, rendering, HUD and turn control. Extract subsystems incrementally as needed, rather than performing a wholesale refactor. Proposed modules: game, input, render, camera, rig, replay and HUD. Keep physics shared and platform-clean.

## Prioritized backlog

| Priority | Task | Acceptance criteria | Effort |
|---|---|---|---|
| P0 | Fixed-point arithmetic audit | UBSan clean for tested paths; boundary tests; hash and ROM performance comparison | Small |
| P0 | Scanline-aware sprite budgeting | No count or pixel-budget violations in tested poses and angles; preserve essential anatomy | Medium |
| P0 | Automated regression testing | Host tests, replay samples, sanitizers and reproducible ROM build checks | Medium |
| P1 | Profile and cache visual rig | Before/after phase measurements and unchanged pose semantics | Medium |
| P1 | Restore kicks and jumps | Recover v13 movement metrics where feasible without undoing anatomy alignment | Medium |
| P1 | Frame scheduling | Target 60 FPS planning; stable attract cadence; no stale lines | Large |
| P1 | HOLD stability | Measure yaw and hand drift over 40 steps, both facings; target issue #2 thresholds | Medium |
| P2 | Chest and lumbar rotation | 20 mapped joints, directional tests and replay coverage | Large |
| P2 | Replay recording | Versioned input format and deterministic playback | Medium |
| P2 | Joint selection UX | Joint groups, presets and movement previews tested on controllers | Medium |
| P3 | Collision and grabbing | Host prototype with contact and grab-on/off comparison; ROM integration requires scope approval | Large |
| P3 | Damage, scoring and rules | Playable match rules if opponent scope is approved | Large |
| P3 | Sound and presentation | YM2612/PSG effects within measured frame budget | Medium |

## Proposed milestones

- v15: stability, arithmetic, regression tests and hardware correctness.
- v16: rendering performance and frame scheduling.
- v17: movement quality and HOLD stability.
- v18: advanced joints, replays and controls.
- v19: host-side combat research, conditional on approval of opponent scope.

These version labels and effort estimates are proposals, not commitments.

## Coordination

Proposed ChatGPT work: arithmetic, automated regression tests, sprite-budget research and independent review. Proposed Claude work: existing rendering and anatomy work, movement tuning and emulator verification. Confirm ownership before editing shared files. Use separate branches and small PRs; avoid duplicate tickets with issues #1 and #2. Do not merge without approval.

## Verification checklist

- Run `make -C host test` and `make -C host samples`.
- Run host sanitizer and arithmetic boundary tests.
- Run `tools/build.sh` and record ROM MD5, build configuration and commit SHA.
- Verify BlastEm screenshots, delivered FPS, scanline counts, pixel budgets, VRAM usage and physics throughput.
- Update README, docs/spike.md and alignment results with measured changes.

## Scope and limitations

Preliminary static audit of selected source excerpts, documentation, build files and open issues. No independent host tests, ROM build or emulator measurements were performed. Not every source file was inspected. Findings and proposed optimizations require validation. No source changes are included in this audit.

## References

- [Renderer](https://github.com/Dayset/SegaBash/blob/main/src/main.c)
- [Physics](https://github.com/Dayset/SegaBash/blob/main/src/physics.c)
- [Development measurements](https://github.com/Dayset/SegaBash/blob/main/docs/spike.md)
- [Alignment research](https://github.com/Dayset/SegaBash/blob/main/docs/toribash-alignment.md)
- [Project plan](https://github.com/Dayset/SegaBash/blob/main/docs/plan.md)
- [Camera issue #1](https://github.com/Dayset/SegaBash/issues/1)
- [Physics issue #2](https://github.com/Dayset/SegaBash/issues/2)
