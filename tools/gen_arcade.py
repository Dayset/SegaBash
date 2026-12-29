#!/usr/bin/env python3
"""Bake the stored moves of VS mode into src/arcade_moves.h, 30 keys a second.

Moves are lists of key poses in joint degrees. The game's own body code
(src/boxes.c, built for the host) turns them into points, and the planted
foot stays where it is. Being hit, falling, getting up and lying knocked out
are recorded here with the game's physics, so the ROM only shows them.
Run from anywhere: python3 tools/gen_arcade.py
"""
import ctypes as C
import math
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NAMES = ("neck abs rpec rsho relb rwri lpec lsho lelb lwri "
         "rglu rhip rkne rank lglu lhip lkne lank").split()
LIMIT = [(-45, 50), (-28, 110)] + [(-48, 110), (-60, 180), (0, 150), (-60, 70)]*2 + \
        [(-25, 75), (-40, 120), (0, 150), (-50, 30)]*2
POINTS, ANKLES = 21, dict(R=15, L=19)

# Fighting stance: left side forward, fists up. lean > 0 is forward, twist > 0
# turns the right shoulder forward.
STANCE = dict(neck=4, abs=8, rpec=20, rsho=38, relb=112, rwri=6, lpec=8, lsho=52, lelb=92, lwri=4,
              rglu=6, rhip=-6, rkne=24, rank=16, lglu=4, lhip=26, lkne=26, lank=2, lean=4, twist=-24)

# (keys to get there, planted foot, changes against the stance). Lower case
# foot: an even rate for a strike, else ease in and out. A: in the air.
MOVES = {
    "IDLE": [],
    "STEP": [      # left foot, then right foot, half a metre
        (3, "R", dict(lhip=48, lkne=44, rhip=-16, rkne=12, rank=24, lean=7)),
        (2, "R", dict(lhip=40, lkne=12, lank=-4, rhip=-22, rkne=14, rank=30, lean=8)),
        (3, "L", dict(lhip=28, lkne=30, lank=8, rhip=6, rkne=60, rank=0, lean=8)),
        (2, "L", {}),
    ],
    "BACK": [
        (3, "L", dict(rhip=-10, rkne=52, rank=6, lhip=34, lkne=30, lank=4, lean=2)),
        (2, "L", dict(rhip=-32, rkne=20, rank=22, lhip=44, lkne=34, lank=8, lean=2)),
        (3, "R", dict(lhip=34, lkne=46, lank=0, rhip=0, rkne=34, rank=16, lean=0)),
        (2, "R", {}),
    ],
    "JAB": [
        (2, "R", dict(lsho=40, lelb=118, twist=-10, rkne=30, lkne=30, lhip=28)),
        (2, "r", dict(lsho=88, lelb=8, lwri=0, lpec=14, twist=-38, lhip=34, lkne=32, rhip=-14, rkne=20, lean=8, abs=10)),
        (1, "r", dict(lsho=90, lelb=4, lwri=0, lpec=16, twist=-40, lhip=34, lkne=32, rhip=-14, rkne=20, lean=9, abs=10)),
        (4, "R", {}),
    ],
    "CROSS": [
        (3, "L", dict(rsho=26, relb=128, twist=-38, rkne=32, lkne=30, lhip=28, abs=4)),
        (3, "l", dict(rsho=90, relb=8, rwri=0, rpec=26, lsho=40, lelb=112, twist=34, lean=14, abs=16,
                      rhip=-24, rkne=22, rank=26, lhip=40, lkne=36)),
        (1, "l", dict(rsho=92, relb=4, rwri=0, rpec=28, lsho=40, lelb=112, twist=38, lean=15, abs=18,
                      rhip=-26, rkne=22, rank=28, lhip=42, lkne=38)),
        (5, "L", {}),
    ],
    "UPPERCUT": [
        (4, "L", dict(rsho=-16, relb=70, twist=-34, abs=26, lean=8, rhip=20, rkne=62, rank=20, lhip=52, lkne=66, lank=10)),
        (3, "l", dict(rsho=112, relb=72, rpec=20, lsho=30, lelb=118, twist=24, abs=-6, lean=0,
                      rhip=-12, rkne=12, rank=-10, lhip=14, lkne=12, lank=0)),
        (2, "L", {}),
    ],
    "FRONTKICK": [  # right leg, chest height
        (4, "L", dict(rhip=76, rkne=104, rank=20, lhip=8, lkne=16, lank=4, lean=-4, twist=4, rsho=30, relb=110)),
        (3, "l", dict(rhip=92, rkne=14, rank=-6, lhip=-8, lkne=10, lank=10, lean=-12, twist=30, abs=14, rsho=6, relb=80)),
        (2, "l", dict(rhip=92, rkne=6, rank=-10, lhip=-12, lkne=8, lank=14, lean=-12, twist=36, abs=14, rsho=4, relb=78)),
        (3, "L", dict(rhip=70, rkne=96, rank=10, lhip=8, lkne=18, lank=4, lean=-4, twist=4)),
        (4, "L", {}),
    ],
    "LOWKICK": [    # right shin against the legs
        (3, "L", dict(rhip=18, rkne=82, rglu=34, twist=-30, lean=2, lhip=14, lkne=24)),
        (3, "l", dict(rhip=50, rkne=16, rank=-16, rglu=20, twist=34, lean=-2, lhip=-4, lkne=22, lank=14, rsho=10, lsho=60)),
        (2, "l", dict(rhip=52, rkne=6, rank=-18, rglu=14, twist=44, lean=-2, lhip=-8, lkne=20, lank=16, rsho=8, lsho=60)),
        (5, "L", {}),
    ],
    "GUARD": [      # cover up and lean back
        (3, "R", dict(rsho=62, relb=132, rpec=34, lsho=66, lelb=130, lpec=34, neck=20, abs=20, lean=-6, rkne=40, lkne=30, lhip=30)),
        (1, "R", dict(rsho=62, relb=132, rpec=34, lsho=66, lelb=130, lpec=34, neck=20, abs=20, lean=-6, rkne=40, lkne=30, lhip=30)),
        (3, "R", {}),
    ],
    "HIGHKICK": [   # right leg up to the head
        (4, "L", dict(rhip=80, rkne=110, twist=-6, lean=-8, lhip=0, lkne=14, rsho=10, lsho=60)),
        (3, "l", dict(rhip=112, rkne=16, rank=-20, twist=14, lean=-26, lhip=-22, lkne=10, lank=16, abs=2, rsho=-10, relb=60)),
        (2, "l", dict(rhip=114, rkne=4, rank=-24, twist=20, lean=-30, lhip=-26, lkne=8, lank=18, abs=0, rsho=-20, relb=50)),
        (4, "L", dict(rhip=70, rkne=96, twist=0, lean=-8, lhip=4, lkne=18)),
        (5, "L", {}),
    ],
    "JUMP": [
        (2, "L", dict(rhip=40, rkne=70, rank=24, lhip=66, lkne=78, lank=14, lean=14, abs=20)),
        (6, "A", dict(rhip=60, rkne=100, rank=-10, lhip=74, lkne=100, lank=-10, lean=4, rsho=60, lsho=70)),
        (6, "A", dict(rhip=10, rkne=30, rank=0, lhip=34, lkne=30, lank=0, lean=2)),
        (2, "L", dict(rhip=36, rkne=66, rank=22, lhip=62, lkne=74, lank=12, lean=12, abs=18)),
        (3, "L", {}),
    ],
    "JUMPKICK": [   # key for key with JUMP, which it takes over in the air
        (2, "L", dict(rhip=40, rkne=70, rank=24, lhip=66, lkne=78, lank=14, lean=14, abs=20)),
        (3, "A", dict(rhip=80, rkne=60, rank=-20, lhip=70, lkne=120, lank=-10, lean=-4, rsho=20, lsho=50)),
        (5, "a", dict(rhip=80, rkne=4, rank=-30, lhip=60, lkne=130, lank=-10, lean=-14, twist=20, rsho=-10, lsho=50)),
        (4, "A", dict(rhip=20, rkne=30, rank=0, lhip=34, lkne=30, lank=0, lean=2)),
        (2, "L", dict(rhip=36, rkne=66, rank=22, lhip=62, lkne=74, lank=12, lean=12, abs=18)),
        (3, "L", {}),
    ],
    "WIN": [        # both fists up, last key stays
        (6, "L", dict(rsho=170, relb=20, rpec=0, lsho=170, lelb=20, lpec=0, neck=-14, abs=0, lean=-2, twist=0,
                      rhip=0, rkne=6, rank=4, lhip=8, lkne=6, lank=0)),
    ],
}

# name: part, push (forward, up, left) in the solver's units, live keys, loose
# joints, keys back to the stance
REACT = dict(HIGH=("HEAD", (-1900, 200, 250), 5, 0, 7), BODY=("ABDOMEN", (-1500, 0, 0), 5, 0, 7),
             LEG=("L_SHIN", (-1100, 200, -500), 5, 0, 7), FALL=("CHEST", (-3000, 1500, 0), 34, 0, 20),
             KO=("ABDOMEN", (-3200, 1300, 200), 60, 1, 0))
LIFT = 150      # highest point of a jump, Q8 metres


class Body:
    """boxes.c on the host, read back through sb_body's leading points."""
    def __init__(self):
        self.dir = tempfile.TemporaryDirectory()
        so = self.dir.name + "/boxes.so"
        glue = self.dir.name + "/glue.c"
        Path(glue).write_text('''
#include "boxes.h"
static sb_body b; static sb_box_motion m;
void start(void) { sb_boxes_init(&b, &m); }
void pose(const int16_t *a, const int16_t *t, int32_t *out) {
    int i;
    sb_boxes_ease(&b, &m, a, t, 1);
    for (i = 0; i < SB_POINT_COUNT; i++) {
        out[3*i] = b.points[i].x; out[3*i+1] = b.points[i].y; out[3*i+2] = b.points[i].z;
    }
}
void react(const int16_t *a, const int16_t *t, int box, int point, const int16_t *push, int live, int loose, int back, int32_t *out) {
    int i, n;
    fx at[3];
    sb_boxes_init(&b, &m); b.gravity_step = -178;
    b.points[SB_PELVIS].x = b.points[SB_PELVIS].z = 0;
    sb_boxes_ease(&b, &m, a, t, 1);
    at[0] = b.points[point].x; at[1] = b.points[point].y; at[2] = b.points[point].z;
    sb_boxes_hit(&b, &m, box, at, push);
    if (loose) for (i = 0; i < SB_JOINT_COUNT; i++) sb_body_set_joint_state(&b, i, i == SB_J_ABS ? SB_HOLD : SB_RELAX);
    for (n = 0; n < live + back; n++) {
        if (n < live) sb_boxes_step(&b, &m); else sb_boxes_ease(&b, &m, a, t, live + back - n);
        for (i = 0; i < SB_POINT_COUNT; i++) { *out++ = b.points[i].x; *out++ = b.points[i].y; *out++ = b.points[i].z; }
    }
}
int box_of(int k) { static const int box[4] = { BOX_HEAD, BOX_CHEST, BOX_ABDOMEN, BOX_L_SHIN }; return box[k]; }''')
        subprocess.run(["gcc", "-O2", "-shared", "-fPIC", "-I", ROOT/"src", "-o", so, glue,
                        ROOT/"src/boxes.c", ROOT/"src/physics.c"], check=True)
        self.lib = C.CDLL(so)
        self.lib.start()

    def pose(self, deg, lean, twist):
        a = (C.c_int16*18)(*[round(64*v) for v in deg])
        p, y = math.radians(-lean)/2, math.radians(twist)/2
        # twist about the vertical after leaning about the side axis
        q = [math.cos(y)*math.cos(p), math.sin(y)*math.sin(p), math.sin(y)*math.cos(p), math.cos(y)*math.sin(p)]
        t = (C.c_int16*4)(*[round(16384*v) for v in q])
        out = (C.c_int32*63)()
        self.lib.pose(a, t, out)
        return list(a), list(t), [[out[3*i+j]/256 for j in range(3)] for i in range(POINTS)]

    def react(self, a, t, part, push, live, loose, back):
        point, k = dict(HEAD=(0, 0), CHEST=(2, 1), ABDOMEN=(3, 2), L_SHIN=(19, 3))[part]
        out = (C.c_int32*(63*(live+back)))()
        self.lib.react((C.c_int16*18)(*a), (C.c_int16*4)(*t), self.lib.box_of(k), point, (C.c_int16*3)(*push),
                       live, loose, back, out)
        return [[[out[63*n+3*i+j]/256 for j in range(3)] for i in range(POINTS)] for n in range(live+back)]


def bake():
    body = Body()
    done = {}
    stance = [STANCE[n] for n in NAMES] + [STANCE["lean"], STANCE["twist"]]

    def frame(v):
        return body.pose(v[:18], v[18], v[19])
    home = frame(stance)
    for name, keys in MOVES.items():
        at, frames, last = stance, [], None
        air = []
        prev = [list(p) for p in home[2]]
        base = prev[4]                          # pelvis over the origin
        prev = [[p[0]-base[0], p[1], p[2]-base[2]] for p in prev]
        a0, t0, _ = home
        frames.append((a0, t0, prev))
        for steps, foot, change in keys:
            to = [dict(STANCE, **change)[n] for n in NAMES + ["lean", "twist"]]
            for i, n in enumerate(NAMES):
                assert LIMIT[i][0] <= to[i] <= LIMIT[i][1], (name, n, to[i])
            even = foot.islower()
            for s in range(1, steps+1):
                w = s/steps
                w = w if even else w*w*(3-2*w)
                v = [p + (q-p)*w for p, q in zip(at, to)]
                a, t, pts = frame(v)
                k = ANKLES.get(foot.upper(), 4)     # in the air the hips go on
                old = frames[-1][2]
                dx, dz = old[k][0]-pts[k][0], old[k][2]-pts[k][2]
                pts = [[p[0]+dx, p[1], p[2]+dz] for p in pts]
                frames.append((a, t, pts))
                if foot in "Aa":
                    air.append(pts)
            at = to
        for n, pts in enumerate(air):
            u = (n+1)/(len(air)+1)
            for p in pts:
                p[1] += LIFT*4*u*(1-u)
        # The stance is turned aside, so a walk drifts. Take that out evenly.
        side = 0 if name == "WIN" else frames[-1][2][4][2]
        for i, (_, _, pts) in enumerate(frames):
            for p in pts:
                p[2] -= side*i/max(1, len(frames)-1)
        done[name] = [f[2] for f in frames]
    home0 = done["IDLE"][0]
    for name, how in REACT.items():
        done[name] = [home0] + body.react(home[0], home[1], *how)
    return done


def main():
    done = bake()
    out = ["/* Generated by tools/gen_arcade.py, do not edit by hand. Q8 metres round the",
           " * hips at the start of a move, 30 keys a second, the first is the stance. */",
           "enum { " + ", ".join("A_" + n for n in done) + ", A_MOVES };"]
    rows, table = [], []
    for name, keys in done.items():
        end = keys[-1][4]
        table.append(f"    {{ {len(rows)}, {len(keys)-1}, {round(end[0])}, {round(end[2])} }},  /* {name.lower()} */")
        rows += ["{{" + ",".join("{%d,%d,%d}" % tuple(math.floor(c+.5) for c in p) for p in k) + "}}," for k in keys]
        far = [max((round(k[i][0]), round(k[i][1]), n) for n, k in enumerate(keys) for i in ii) for ii in ((8, 12), (16, 20))]
        print(f"{name:10} {len(keys)-1:3} keys, furthest (ahead, height, key): hand {far[0]} foot {far[1]}")
    out += ["static const struct { u16 first; u8 steps; s16 dx, dz; } arc_moves[A_MOVES] = {", *table, "};",
            f"static const sb_pose arc_keys[{len(rows)}] = {{", *rows, "};", ""]
    (ROOT/"src/arcade_moves.h").write_text("\n".join(out))
    print(len(rows), "keys,", len(rows)*126, "bytes")


if __name__ == "__main__":
    main()
