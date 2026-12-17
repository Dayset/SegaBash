#!/bin/sh
# Boot out/rom.bin in BlastEm under Xvfb and save a screenshot.
# Usage: tools/screenshot.sh [output.png]   (default docs/hello.png)
# WAIT=seconds sets delay before capture (default 5).
# Needs host packages: xvfb, scrot, xdotool (apt, ephemeral).
set -e
cd "$(dirname "$0")/.."
OUT="${1:-docs/hello.png}"
BLASTEM="${BLASTEM:-/usr/games/blastem}"
[ -x "$BLASTEM" ] || BLASTEM="$HOME/workspace/toolchain/blastem-root/usr/games/blastem"

# BlastEm 0.6.3 pops a modal "Failed to set vsync" dialog under Xvfb and
# blocks on it. Shim SDL_GL_SetSwapInterval to report success.
# LP_NUM_THREADS=0 below: Mesa's default llvmpipe crashed BlastEm
# with "stack smashing detected" inside libgallium in about half of
# the runs (docs/toolchain.md, trap 7).
if [ ! -f /tmp/segabash-shim.so ]; then
    cat > /tmp/segabash-shim.c <<'EOF'
int SDL_GL_SetSwapInterval(int i) { (void)i; return 0; }
int SDL_ShowSimpleMessageBox(unsigned f, const char *t, const char *m, void *w)
{ (void)f; (void)t; (void)m; (void)w; return 0; }
EOF
    gcc -shared -fPIC -o /tmp/segabash-shim.so /tmp/segabash-shim.c
fi

export DISPLAY=:99 LIBGL_ALWAYS_SOFTWARE=1 SDL_AUDIODRIVER=dummy \
    LP_NUM_THREADS=0
Xvfb :99 -screen 0 800x600x24 +extension GLX &
XV=$!
sleep 1
LD_PRELOAD=/tmp/segabash-shim.so "$BLASTEM" out/rom.bin 640 480 &
BP=$!
sleep "${WAIT:-5}"
rm -f /tmp/segabash-shot.png
scrot /tmp/segabash-shot.png
kill $BP $XV 2>/dev/null || true
python3 -c "
from PIL import Image
Image.open('/tmp/segabash-shot.png').crop((80, 60, 720, 540)).save('$OUT')
print('saved $OUT')"
