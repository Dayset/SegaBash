# Palette motion demo ROM. Same toolchain and flags as the game.
# Build: ./build.sh   Output: out/rom.bin
GDK ?= $(HOME)/workspace/toolchain/SGDK
override EXTRA_FLAGS += -fno-store-merging
include $(GDK)/makefile.gen
LIBGCC := $(GDK)/lib/libgcc.a -Wl,--build-id=none
