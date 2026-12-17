# SegaBash

A turn-based ragdoll fighting game for the Sega Genesis / Mega Drive,
inspired by Toribash. Fighters are built entirely from sphere sprites,
in the tradition of Ballz 3D (1994): no polygons, no rotation, depth
is just a bigger or smaller pre-rendered ball.

You do not punch or kick directly. Time pauses, you set the state of
each joint (contract, extend, hold, relax), then a fixed number of
frames plays out under physics. Win by damage, dismemberment, or
knocking your opponent onto the ground wrong.

Status: research phase, no code yet. See [docs/research.md](docs/research.md)
for the hardware budget, physics approach, control design, and the
open 3D vs 2D decision.

Planned stack: SGDK (C, m68k), fixed-point Verlet physics core that
also compiles on host for tests, BlastEm for verification.

This is an unofficial fan project, not affiliated with Sega or with
Toribash / Nabi Studios.
