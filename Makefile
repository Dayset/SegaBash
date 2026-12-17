# SegaBash build. Toolchain setup: docs/toolchain.md, tools/setup-toolchain.sh
# GDK defaults to the workspace toolchain; override with GDK=/path make
GDK ?= $(HOME)/workspace/toolchain/SGDK
override EXTRA_FLAGS += -fno-store-merging
include $(GDK)/makefile.gen
# SGDK shipped libgcc is the 68000 build; the apt m68k-linux-gnu libgcc
# is 68020+ and can trap on a real 68000. build-id would overlap vectors.
LIBGCC := $(GDK)/lib/libgcc.a -Wl,--build-id=none
