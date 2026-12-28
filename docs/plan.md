# SegaBash meta plan

Goal: a playable Toribash-like turn-based ragdoll fighter ROM for
Sega Genesis / Mega Drive. Sphere sprites, simplified joints, smooth
over detailed. One warrior for the player and, decided by Dayset on
2026-12-28, a second fighter who is a CPU bot (VS CPU, see the end of
docs/spike.md). No mode for two players: they cannot plan in secret on one
screen. Everything below about two players is the earlier plan and no longer
applies.

## Done

- Research and design: docs/research.md. Hardware budget, physics
  approach, controls, Ballz and Batman & Robin references, decisions.
- Repo: github.com/Dayset/SegaBash, main is the only branch so far.
- Toolchain: SGDK 2.11, m68k gcc 13.3, Temurin JRE, BlastEm, all
  persistent under ~/workspace/toolchain, reproducible with
  tools/setup-toolchain.sh. Details and traps: docs/toolchain.md.
- Hello ROM: sphere sprites on screen in BlastEm, reproducible build,
  MD5 recorded in chat and commit history.
- Physics core: fixed-point Verlet ragdoll, 21 points, 18 joints,
  deterministic, host tests pass. host/README.md.
- VS CPU: rounds against a bot with ready-made moves and live physics after
  a blow.
- One-warrior game: seven modes, planning with previews, replays, saves,
  arena, title film, music, the game's own ROM header. README.md has the
  state, docs/spike.md the measurements.

## Left

- A try on a real console. All testing so far is in emulators.

## Earlier plan: in progress

- ROM spike: physics in the ROM, two ball-men, pad joint selection,
  contract/extend/hold/relax, turn advance, measured physics rate,
  screenshot. This decides 3D simulation readability from pixels.

## Earlier plan: milestones after the spike

1. Turn loop proper: planning, ghost preview, both lock in, simulate,
   playback. 2P simultaneous planning on two pads.
2. Contact: fighter vs fighter sphere collision, damage score,
   ground DQ, dojo ring. First real match.
3. Grab, dismemberment, blood if sprite budget allows.
4. Arena presentation: line-scroll perspective floor, shadows,
   background, HUD, menus, mode presets (frames per turn, gravity,
   DQ on/off, dojo size as data).
5. Single player: sandbox, scripted opponent sequences, replays
   (joint states per turn, deterministic sim replays them).
6. Sound: YM2612 impacts, PSG UI. Custom ROM header.
   Title screen with attract replay in background: requested by
   Dayset 2026-12-17, pulled forward into visual pass v2. Boot to
   title, PRESS START, scripted joint-state replay loop behind it,
   which doubles as the replay format proof.
7. Polish: pose presets and joint groups for fast input, tutorial
   moves, balance tuning from playtests.

## Tools and workflow

- Build: tools/build.sh. Host tests: make -C host test.
- Verify: BlastEm screenshot via tools/screenshot.sh, every ROM
  claim checked against a screenshot or a measured number.
- Push: GitHub snapshot push of text files, remote head checked
  before, commit SHA verified after. ROM and PNG stay local until
  a binary push path is set up.
- Decisions go in docs/research.md as dated sections. Status and
  controls go in README.md. This file is the roadmap.

## Earlier plan: decisions that were open

- 3D simulation vs 2D plane, decided by spike pixels and pad feel.
- 1P scope: sandbox plus scripted opponent, or AI research project.
- 3-button pad minimum, 6-button extras assumed available or not.
- Blood and dismemberment in, or clean sport version.
- CI: GitHub Actions build check would need the toolchain in CI,
  worth it once the spike lands, not before.

## Risks, named

- 20 sprites per scanline when bodies grapple horizontally.
  Mitigation: fewer bigger balls, depth sort, flicker rotation.
- Joint selection UX on a D-pad with no mouse. Mitigation: ghost
  preview, pose presets, joint groups.
- 64-bit fixed-point helpers on 68000 are library calls. Mitigation:
  turn precompute budget, profile in ROM, optimise only if measured.
- IP: SegaBash name, no Toribash assets or branding. Fan project.

## Replay storage

A replay is inputs, not video. Deterministic sim means storing joint
states per turn replays the match exactly: 18 joints x 2 bits = 5
bytes per fighter per turn, 10 bytes both fighters, a 100-turn match
is about 1000 bytes plus a small header (mode, seed, version).

Storage tiers, in order:
1. Work RAM: last match replay during the session, free.
2. Cartridge SRAM: battery-backed save RAM declared in the ROM
   header, SGDK sram.h read/write. 8 KB SRAM holds about 10 matches.
   Emulators persist it as a .srm file, flash carts as a save file.
3. Export code: replay bytes shown as a text code on screen, entered
   on another console or shared. Long for a full match, fine for a
   short highlight, and it works on a plain ROM with no save hardware.
4. EverDrive SD card via SGDK ext/everdrive.h MMC block read/write,
   if we ever want files. Optional, hardware-specific.
