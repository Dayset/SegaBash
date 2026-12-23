#!/bin/sh
# Boot a profile ROM (see src/main.c SB_PROF), play one turn, save a
# GST state for tools/prof_dump.py. Usage: tools/prof_bench.sh ROM OUTDIR
# Needs a blastem.cfg with "state_format gst" and "save_path /tmp/bstate".
# Waits are host seconds; raise TWAIT when the emulator runs slow.
ROM=$1; OUT=$2; mkdir -p $OUT; rm -rf /tmp/bstate
pkill -f "Xvfb :95" 2>/dev/null; sleep 0.5; rm -f /tmp/.X95-lock
export DISPLAY=:95 LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy LP_NUM_THREADS=0 GALLIUM_DRIVER=softpipe
Xvfb :95 -screen 0 800x600x24 +extension GLX >/dev/null 2>&1 & XV=$!
sleep 1.5
LD_PRELOAD=/tmp/segabash-shim.so /usr/games/blastem $ROM 640 480 >$OUT/blastem.log 2>&1 & BP=$!
sleep 12
W=$(xdotool search --name BlastEm | head -1); timeout 3 xdotool windowfocus --sync "$W" 2>/dev/null || true
k() { xdotool keydown $1; sleep ${2:-0.12}; xdotool keyup $1; sleep ${3:-0.25}; }
k Return 0.2 8
k Return 0.15 ${TWAIT:-25}
k grave 0.2 2
cp $(find /tmp/bstate -name '*.gst' | head -1) $OUT/state.gst 2>/dev/null
scrot -o $OUT/shot.png
kill $BP $XV 2>/dev/null; wait 2>/dev/null
