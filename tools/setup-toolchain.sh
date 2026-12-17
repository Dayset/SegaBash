#!/bin/sh
# Reproduce the SegaBash toolchain under ~/workspace/toolchain.
# Tested on Ubuntu 24.04 x86_64. Safe to re-run; existing pieces are kept.
# Everything lands in ~/workspace so it survives VM replacement.
# Only host basics are assumed: git, curl, make, gcc, python3, tar.
set -e

TC="$HOME/workspace/toolchain"
GDK="$TC/SGDK"
mkdir -p "$TC/bin"

# 1. m68k compiler: Ubuntu gcc-m68k-linux-gnu 13.3, extracted from .deb
#    files into the workspace instead of installed system wide.
#    The extracted tree is relocatable (gcc finds cc1 relative to itself).
if [ ! -x "$TC/apt-root/usr/bin/m68k-linux-gnu-gcc" ]; then
    echo "== m68k compiler (apt .deb extraction)"
    tmp=$(mktemp -d)
    (cd "$tmp" && apt-get download gcc-13-m68k-linux-gnu \
        binutils-m68k-linux-gnu cpp-13-m68k-linux-gnu \
        gcc-m68k-linux-gnu libgcc-13-dev-m68k-cross)
    mkdir -p "$TC/apt-root"
    for d in "$tmp"/*.deb; do dpkg-deb -x "$d" "$TC/apt-root"; done
    rm -rf "$tmp"
fi
for t in gcc as ld objcopy nm ar ranlib objdump strip cpp; do
    ln -sf "$TC/apt-root/usr/bin/m68k-linux-gnu-$t" "$TC/bin/m68k-elf-$t"
done

# 2. Java for rescomp/sizebnd: Temurin JRE 21 tarball.
if [ ! -x "$TC/jre/bin/java" ]; then
    echo "== Temurin JRE 21"
    curl -sL -o /tmp/segabash-jre.tar.gz \
        "https://api.adoptium.net/v3/binary/latest/21/ga/linux/x64/jre/hotspot/normal/eclipse"
    mkdir -p "$TC/jre"
    tar xzf /tmp/segabash-jre.tar.gz -C "$TC/jre" --strip-components=1
fi

# 3. SGDK v2.11 from the official repo.
if [ ! -d "$GDK/.git" ]; then
    echo "== SGDK v2.11 clone"
    git clone --depth 1 --branch v2.11 https://github.com/Stephane-D/SGDK.git "$GDK"
fi
export PATH="$TC/jre/bin:$TC/bin:$GDK/bin:$PATH"

# 4. Native SGDK tools (shipped ones are Windows .exe): sjasm, bintos.
if [ ! -x "$GDK/bin/sjasm" ]; then
    echo "== build sjasm + bintos"
    (cd "$GDK/tools/sjasm/src" && make -j4 >/dev/null && cp sjasm "$GDK/bin/sjasm")
    (cd "$GDK/tools/bintos" && gcc -O2 -o bintos src/*.c && cp bintos "$GDK/bin/bintos")
fi
for t in as ld nm ar objcopy ranlib; do
    ln -sf "$TC/bin/m68k-elf-$t" "$GDK/bin/$t"
done

# 5. Rebuild libmd.a with our compiler. The shipped libmd.a carries LTO
#    bytecode tied to the exact GCC that built it; mixing compilers can
#    produce a ROM that renders but has frozen game state. Always clean:
#    makelib.gen does not track header dependencies.
echo "== rebuild libmd.a (release + debug)"
rm -rf "$GDK/out/release" "$GDK/out/debug"
(cd "$GDK" && make -f makelib.gen PREFIX=m68k-elf- release >/dev/null)
(cd "$GDK" && make -f makelib.gen PREFIX=m68k-elf- debug >/dev/null)

# 6. BlastEm 0.6.3, extracted .deb (needs system SDL2/GL libs at runtime).
if [ ! -x "$TC/blastem-root/usr/games/blastem" ]; then
    echo "== BlastEm (apt .deb extraction)"
    tmp=$(mktemp -d)
    (cd "$tmp" && apt-get download blastem && dpkg-deb -x blastem_*.deb "$TC/blastem-root")
    rm -rf "$tmp"
fi

echo "== versions"
"$TC/bin/m68k-elf-gcc" --version | head -1
"$TC/jre/bin/java" -version 2>&1 | head -1
git -C "$GDK" rev-parse HEAD
"$TC/blastem-root/usr/games/blastem" -v
echo "done. Build with: tools/build.sh"
