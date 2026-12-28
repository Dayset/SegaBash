#!/usr/bin/env python3
"""Bake the CPU fighter's moves into src/bot_moves.h.

Each move is a list of key poses in joint degrees. The game's own body code
(src/boxes.c, built for the host) turns them into points, so a move is a
body the solver could hold, and the live physics can take over at any step.
The planted foot stays where it is. No joint turns faster than the player's
joints can at 200% power; a key that asks for more takes longer.
Run from anywhere: python3 tools/gen_bot.py
"""
import ctypes as C
import math
import subprocess
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
NAMES = ("neck abs rpec rsho relb rwri lpec lsho lelb lwri "
         "rglu rhip rkne rank lglu lhip lkne lank").split()
RATE = [5, 5] + [8, 12, 16, 10]*2 + [6, 10, 16, 11]*2     # degrees a step
LIMIT = [(-45, 50), (-28, 110)] + [(-48, 110), (-60, 180), (0, 150), (-60, 70)]*2 + \
        [(-25, 75), (-40, 120), (0, 150), (-50, 30)]*2
POINTS, ANKLES = 21, dict(R=15, L=19)

# Fighting stance: left side forward, fists up. lean > 0 is forward, twist > 0
# turns the right shoulder forward.
STANCE = dict(neck=4, abs=8, rpec=20, rsho=38, relb=112, rwri=6, lpec=8, lsho=52, lelb=92, lwri=4,
              rglu=6, rhip=-6, rkne=24, rank=16, lglu=4, lhip=26, lkne=26, lank=2, lean=4, twist=-24)

# (steps to get there at least, planted foot, changes against the stance).
# Lower case foot: an even rate for a strike, else ease in and out.
MOVES = {
    "IDLE": [],
    "STEP": [      # left foot, then right foot, half a metre
        (5, "R", dict(lhip=48, lkne=44, rhip=-16, rkne=12, rank=24, lean=7)),
        (4, "R", dict(lhip=40, lkne=12, lank=-4, rhip=-22, rkne=14, rank=30, lean=8)),
        (5, "L", dict(lhip=28, lkne=30, lank=8, rhip=6, rkne=60, rank=0, lean=8)),
        (4, "L", {}),
    ],
    "BACK": [
        (5, "L", dict(rhip=-10, rkne=52, rank=6, lhip=34, lkne=30, lank=4, lean=2)),
        (4, "L", dict(rhip=-32, rkne=20, rank=22, lhip=44, lkne=34, lank=8, lean=2)),
        (5, "R", dict(lhip=34, lkne=46, lank=0, rhip=0, rkne=34, rank=16, lean=0)),
        (4, "R", {}),
    ],
    "JAB": [
        (4, "R", dict(lsho=40, lelb=118, twist=-10, rkne=30, lkne=30, lhip=28)),
        (4, "r", dict(lsho=88, lelb=8, lwri=0, lpec=14, twist=-38, lhip=34, lkne=32, rhip=-14, rkne=20, lean=8, abs=10)),
        (2, "r", dict(lsho=90, lelb=4, lwri=0, lpec=16, twist=-40, lhip=34, lkne=32, rhip=-14, rkne=20, lean=9, abs=10)),
        (6, "R", {}),
    ],
    "CROSS": [
        (5, "L", dict(rsho=26, relb=128, twist=-38, rkne=32, lkne=30, lhip=28, abs=4)),
        (5, "l", dict(rsho=90, relb=8, rwri=0, rpec=26, lsho=40, lelb=112, twist=34, lean=14, abs=16,
                      rhip=-24, rkne=22, rank=26, lhip=40, lkne=36)),
        (2, "l", dict(rsho=92, relb=4, rwri=0, rpec=28, lsho=40, lelb=112, twist=38, lean=15, abs=18,
                      rhip=-26, rkne=22, rank=28, lhip=42, lkne=38)),
        (8, "L", {}),
    ],
    "UPPERCUT": [
        (6, "L", dict(rsho=-16, relb=70, twist=-34, abs=26, lean=8, rhip=20, rkne=62, rank=20, lhip=52, lkne=66, lank=10)),
        (6, "l", dict(rsho=112, relb=72, rpec=20, lsho=30, lelb=118, twist=24, abs=-6, lean=0,
                      rhip=-12, rkne=12, rank=-10, lhip=14, lkne=12, lank=0)),
        (8, "L", {}),
    ],
    "FRONTKICK": [  # right leg, chest height
        (6, "L", dict(rhip=76, rkne=104, rank=20, lhip=8, lkne=16, lank=4, lean=-4, twist=4, rsho=30, relb=110)),
        (5, "l", dict(rhip=92, rkne=14, rank=-6, lhip=-8, lkne=10, lank=10, lean=-12, twist=30, abs=14, rsho=6, relb=80)),
        (2, "l", dict(rhip=92, rkne=6, rank=-10, lhip=-12, lkne=8, lank=14, lean=-12, twist=36, abs=14, rsho=4, relb=78)),
        (6, "L", dict(rhip=70, rkne=96, rank=10, lhip=8, lkne=18, lank=4, lean=-4, twist=4)),
        (6, "L", {}),
    ],
    "LOWKICK": [    # right shin against the legs
        (5, "L", dict(rhip=18, rkne=82, rglu=34, twist=-30, lean=2, lhip=14, lkne=24)),
        (5, "l", dict(rhip=50, rkne=16, rank=-16, rglu=20, twist=34, lean=-2, lhip=-4, lkne=22, lank=14, rsho=10, lsho=60)),
        (2, "l", dict(rhip=52, rkne=6, rank=-18, rglu=14, twist=44, lean=-2, lhip=-8, lkne=20, lank=16, rsho=8, lsho=60)),
        (8, "L", {}),
    ],
    "GUARD": [      # cover up and lean back
        (5, "R", dict(rsho=62, relb=132, rpec=34, lsho=66, lelb=130, lpec=34, neck=20, abs=20, lean=-6, rkne=40, lkne=30, lhip=30)),
        (8, "R", dict(rsho=62, relb=132, rpec=34, lsho=66, lelb=130, lpec=34, neck=20, abs=20, lean=-6, rkne=40, lkne=30, lhip=30)),
        (6, "R", {}),
    ],
}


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
}''')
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


def bake():
    body = Body()
    done = {}
    stance = [STANCE[n] for n in NAMES] + [STANCE["lean"], STANCE["twist"]]

    def frame(v):
        return body.pose(v[:18], v[18], v[19])
    home = frame(stance)
    for name, keys in MOVES.items():
        at, frames, last = stance, [], None
        x = z = 0.0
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
            steps = max([steps] + [math.ceil(abs(q-p)*(1 if even else 1.5)/(1.24*r))
                                   for p, q, r in zip(at, to, RATE)])
            for s in range(1, steps+1):
                w = s/steps
                w = w if even else w*w*(3-2*w)
                v = [p + (q-p)*w for p, q in zip(at, to)]
                a, t, pts = frame(v)
                k = ANKLES[foot.upper()]
                old = frames[-1][2]
                dx, dz = old[k][0]-pts[k][0], old[k][2]-pts[k][2]
                pts = [[p[0]+dx, p[1], p[2]+dz] for p in pts]
                for i in range(18):
                    turn = abs(a[i]-frames[-1][0][i])/64
                    if turn > 1.25*RATE[i]+.1:
                        raise SystemExit(f"{name}: {NAMES[i]} turns {turn:.1f} degrees in step {len(frames)}, "
                                         f"the player's can do {1.25*RATE[i]:.1f}")
                frames.append((a, t, pts))
            at = to
        # The stance is turned aside, so a walk drifts. Take that out evenly.
        side = frames[-1][2][4][2]
        for i, (_, _, pts) in enumerate(frames):
            for p in pts:
                p[2] -= side*i/max(1, len(frames)-1)
        done[name] = frames
    return done


def main():
    done = bake()
    out = ["/* Generated by tools/gen_bot.py, do not edit by hand. One key per step,",
           " * the first is the stance. Q8 metres round the pelvis at the start,",
           " * joint angles in BOX_DEG units and the root turn in Q14. */",
           "typedef struct { int16_t xyz[SB_POINT_COUNT][3], angle[SB_JOINT_COUNT], turn[4]; } bot_key;",
           "enum { " + ", ".join("BOT_" + n for n in done) + ", BOT_MOVES };"]
    rows, table = [], []
    for name, frames in done.items():
        end = frames[-1][2][4]
        table.append(f"    {{ {len(rows)}, {len(frames)-1}, {round(end[0])}, {round(end[2])} }},  /* {name.lower()} */")
        for a, t, pts in frames:
            rows.append("  {{" + ",".join("{%d,%d,%d}" % tuple(math.floor(c+.5) for c in p) for p in pts) + "},{" +
                        ",".join(map(str, a)) + "},{" + ",".join(map(str, t)) + "}},")
    out += ["static const struct { uint16_t first; uint8_t steps; int16_t dx, dz; } bot_moves[BOT_MOVES] = {", *table, "};",
            f"static const bot_key bot_keys[{len(rows)}] = {{", *rows, "};", ""]
    (ROOT/"src/bot_moves.h").write_text("\n".join(out))
    print(len(rows), "keys,", len(rows)*170, "bytes;",
          ", ".join(f"{n.lower()} {len(f)-1}" for n, f in done.items()))


if __name__ == "__main__":
    main()
