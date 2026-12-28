# Toolchain

Set up 2026-12-16 on Ubuntu 24.04 x86_64. Everything lives under
`~/workspace/toolchain/` so it survives VM replacement. One script
reproduces it: `tools/setup-toolchain.sh` (idempotent, safe to re-run).

## What is installed where

| Piece | Version | Location |
|---|---|---|
| SGDK | 2.11, commit ef9292c03fe33a2f8af3a2589ab856a53dcef35c | `~/workspace/toolchain/SGDK` |
| m68k gcc | Ubuntu gcc-m68k-linux-gnu 13.3.0 | `~/workspace/toolchain/apt-root` |
| m68k binutils | 2.42 | same apt-root tree |
| Java (rescomp, sizebnd) | Temurin JRE 21.0.13.1+2 | `~/workspace/toolchain/jre` |
| BlastEm | 0.6.3-pre (Ubuntu package 0.6.3.4-1build1) | `~/workspace/toolchain/blastem-root` |
| m68k-elf-* symlinks | point at the apt-root tools | `~/workspace/toolchain/bin` |

Total toolchain size is about 462 MB. Host basics assumed present:
git, curl, make, host gcc, python3 (with PIL for screenshots), tar.

## Route chosen and why

SGDK ships a Windows bundle; on Linux you provide m68k-elf-gcc yourself.
Options were MarsDev (builds GCC from source, slow), doragasu Docker
image (no Docker on this VM), and Ubuntu's gcc-m68k-linux-gnu. We took
the apt route with a twist for persistence: instead of installing the
compiler system wide, `setup-toolchain.sh` downloads the .deb files
with `apt-get download` and extracts them into
`~/workspace/toolchain/apt-root`. The extracted GCC is relocatable, it
finds cc1 relative to its own path, verified by building from a clean
shell with only `/usr/bin:/bin` on PATH. Java is a Temurin tarball in
the workspace for the same reason. BlastEm is an extracted .deb too,
but it still needs system SDL2 and GL libraries at runtime.

Ephemeral, will need reinstalling after a VM replacement if the
workspace tree is ever lost: nothing for building. For screenshots
only: `apt-get install -y xvfb scrot xdotool blastem` (xvfb was
already in the base image; scrot, xdotool and a system blastem were
apt installed during setup and are not required, the extracted
BlastEm works).

## Traps already handled, do not undo

1. **LTO trap.** SGDK's shipped `lib/libmd.a` carries LTO bytecode tied
   to the exact GCC build that made it. Linking it with a different
   GCC can give a ROM that renders but has frozen game state. The
   setup script rebuilds libmd.a (release and debug) from source with
   our compiler, clean every time, because makelib.gen does not track
   header dependencies.
2. **libgcc.** Ubuntu's m68k libgcc is built for 68020+ and can emit
   instructions that trap on a real 68000. The project Makefile links
   SGDK's shipped 68000-safe `lib/libgcc.a` explicitly instead of
   `-lgcc`, plus `-Wl,--build-id=none` so the Linux target linker does
   not place a build-id note over the vector table.
3. **Store merging.** Makefile adds `-fno-store-merging` before
   including makefile.gen. GCC otherwise merges adjacent byte stores
   into a word store, which is an address error at odd addresses on
   the 68000.
4. **Truncated fx load.** `(int16_t)(fx_value >> 8)` read straight
   from memory compiles to a word load at address+1, odd, address
   error on the 68000. Force a 32-bit load first, `hi16_of` in
   physics.c and the same pattern in target_capture. It bit v4, v16
   and the training ball in #23, whose first simulated step crashed
   in capture_step. `tools/build.sh` now runs
   `tools/check_alignment.py` over the linked ROM and fails the
   build on any word/long access to an odd absolute RAM address,
   because host tests cannot see 68000 codegen.
5. **Native tools.** SGDK's `bin/` tools sjasm and bintos ship as
   Windows .exe. The setup script builds them from `SGDK/tools/` and
   drops them in `SGDK/bin/`, plus m68k tool symlinks there because
   SGDK recipes call them bare and gcc uses `-B$(BIN)`.
6. **BlastEm vsync dialog.** BlastEm 0.6.3 under Xvfb pops a modal
   "Failed to set vsync to off" dialog and blocks. `tools/screenshot.sh`
   LD_PRELOADs a tiny shim making SDL_GL_SetSwapInterval report
   success. Without it, headless screenshots hang on the dialog.
7. **Sprite links.** `VDP_setSprite` leaves the link field at 0, which
   ends the sprite chain, so only sprite 0 draws. Use
   `VDP_setSpriteFull` with link = next index. Caught by the first
   screenshot, one ball instead of ten.
8. **llvmpipe crash.** Under Xvfb, Mesa's threaded llvmpipe crashed
   BlastEm ("stack smashing detected", backtrace in libgallium) in
   about half of the runs. `tools/screenshot.sh` and
   `tools/scenario.sh` set `LP_NUM_THREADS=0`, which fixes it at
   full speed; `GALLIUM_DRIVER=softpipe` also works but runs at
   12 fps.

## Build

```sh
tools/build.sh          # from a clean shell, output out/rom.bin
```

build.sh sets GDK and PATH (jre, toolchain bin, SGDK bin), regenerates
`src/sphere_tiles.h` via `tools/gen_sphere.py`, and runs
`make release`. The Makefile defaults GDK to
`~/workspace/toolchain/SGDK`, override with `GDK=/path make release`.
Debug build: `make debug`. sizebnd pads the ROM to a multiple of 128 KB
and writes an XOR as checksum; build.sh then puts Sega's own word sum and
the real end address into the header. The names in the header are in
`src/boot/rom_head.c`, which SGDK's makefile takes instead of its sample.

## Verify

```sh
tools/screenshot.sh     # BlastEm under Xvfb, writes docs/hello.png
```

Hello ROM proof, 2026-12-16: `out/rom.bin`, 131072 bytes, MD5
`625bebab4d31929d003e2f505e2998dc`, identical across a clean rebuild.
Boots in BlastEm 0.6.3, screenshot in `docs/hello.png`: SEGABASH text
plus ten sphere sprites, five red and five blue, from one 32x32 tile
set and two palettes.
