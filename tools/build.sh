#!/bin/sh
# Build SegaBash ROM from a clean shell. Output: out/rom.bin
set -e
cd "$(dirname "$0")/.."
export GDK="${GDK:-$HOME/workspace/toolchain/SGDK}"
export LD_LIBRARY_PATH="$HOME/workspace/toolchain/apt-root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export PATH="$HOME/workspace/toolchain/jre/bin:$HOME/workspace/toolchain/bin:$GDK/bin:$PATH"
python3 tools/gen_sphere.py
python3 tools/gen_backdrop.py
make release "$@"
ls -l out/rom.bin
md5sum out/rom.bin
