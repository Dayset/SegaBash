#!/bin/sh
# Build SegaBash ROM from a clean shell. Output: out/rom.bin
set -e
cd "$(dirname "$0")/.."
export GDK="${GDK:-$HOME/workspace/toolchain/SGDK}"
export LD_LIBRARY_PATH="$HOME/workspace/toolchain/apt-root/usr/lib/x86_64-linux-gnu${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export PATH="$HOME/workspace/toolchain/jre/bin:$HOME/workspace/toolchain/bin:$GDK/bin:$PATH"
python3 tools/gen_sphere.py
python3 tools/gen_backdrop.py
python3 tools/gen_music.py
python3 tools/gen_bot_art.py
make release "$@"
# The header's end address and Sega's checksum (sum of all words after the
# header; SGDK's tool writes an XOR there).
python3 - out/rom.bin <<'EOF'
import struct, sys
d = bytearray(open(sys.argv[1], 'rb').read())
d[0x1A4:0x1A8] = struct.pack('>I', len(d) - 1)
d[0x18E:0x190] = struct.pack('>H', sum(struct.unpack('>%dH' % (len(d) // 2 - 256), d[512:])) & 0xFFFF)
open(sys.argv[1], 'wb').write(d)
EOF
# 68000 traps on word/long access at odd addresses, and GCC can emit
# one for (int16_t)(fx >> 8) read from memory. Host tests cannot see
# that codegen, so check the linked ROM every build.
m68k-elf-objdump -d out/rom.out > out/rom.asm
python3 tools/check_alignment.py < out/rom.asm
ls -l out/rom.bin
md5sum out/rom.bin
