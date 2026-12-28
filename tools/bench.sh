#!/bin/sh
# Scripted timing run (src/bench_script.h) in headless BlastEm, about 30
# times real time. Usage: tools/bench.sh [extra make flags, e.g.
# -DSCRIPT_MODE=5 for Soccer]. Prints per scene: VBlanks, frames drawn,
# floor rebuilds and scanlines of work per frame by phase. Overwrites out/.
set -e
cd "$(dirname "$0")/.."
sh tools/build.sh EXTRA_FLAGS="-DSB_SCRIPT $*" >/tmp/segabash-bench.log 2>&1 ||
    { tail -20 /tmp/segabash-bench.log; exit 1; }
# BlastEm opens a terminal for KDebug text unless it already has one.
XDG_DATA_HOME=$(mktemp -d) SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    timeout 60 script -qec "${BLASTEM:-/usr/games/blastem} -b 5200 out/rom.bin" /dev/null </dev/null |
    sed -n 's/^KDEBUG MESSAGE: //p'
