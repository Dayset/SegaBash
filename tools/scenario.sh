#!/bin/sh
# Boot out/rom.bin in BlastEm under Xvfb, drive pad 1 with xdotool and
# save screenshots. Usage: tools/scenario.sh OUTDIR
# Steps: attract shot, Start, hold Right (planning rotation), shot,
# release and settle shot, Start tap (one turn plays), shot.
# BlastEm keys: arrows d-pad, Return Start, a/s/d A/B/C.
set -e
cd "$(dirname "$0")/.."
OUT="${1:-/tmp/scenario}"
mkdir -p "$OUT"
BLASTEM="${BLASTEM:-/usr/games/blastem}"
[ -f /tmp/segabash-shim.so ] || sh tools/screenshot.sh /tmp/segabash-null.png >/dev/null 2>&1 || true
pkill -f "Xvfb :98" 2>/dev/null && sleep 1; rm -f /tmp/.X98-lock
export DISPLAY=:98 LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy \
    LP_NUM_THREADS=0
Xvfb :98 -screen 0 800x600x24 +extension GLX >/dev/null 2>&1 & XV=$!
trap 'kill $BP $XV 2>/dev/null; wait 2>/dev/null' EXIT
sleep 2
LD_PRELOAD=/tmp/segabash-shim.so "$BLASTEM" out/rom.bin 640 480 >/tmp/segabash-blastem.log 2>&1 & BP=$!
shot() {
    scrot -o /tmp/segabash-scn.png
    python3 -c "
from PIL import Image
Image.open('/tmp/segabash-scn.png').crop((80, 60, 720, 540)).save('$OUT/$1.png')"
}
sleep "${WAIT:-10}"
W=$(xdotool search --name BlastEm | head -1)
xdotool windowfocus --sync "$W" || true
shot attract
xdotool keydown Return; sleep 0.3; xdotool keyup Return; sleep 3
shot planning
xdotool keydown Right; sleep "${HOLD:-6}"; shot rotating; xdotool keyup Right
sleep 2
shot settled
xdotool keydown Return; sleep 0.2; xdotool keyup Return; sleep 4
shot turn
echo "saved $OUT/{attract,planning,rotating,settled,turn}.png"
