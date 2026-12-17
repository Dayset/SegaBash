#!/bin/sh
# Build SegaBash ROM from a clean shell. Output: out/rom.bin
set -e
cd "$(dirname "$0")/.."
export GDK="${GDK:-$HOME/workspace/toolchain/SGDK}"
export PATH="$HOME/workspace/toolchain/jre/bin:$HOME/workspace/toolchain/bin:$GDK/bin:$PATH"
python3 tools/gen_sphere.py
make release "$@"
ls -l out/rom.bin
md5sum out/rom.bin
