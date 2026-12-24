#!/bin/sh
# Build the synthetic guest programs in this directory as ARMv6K ELF images laid out the way
# `romtool elf` lays out the real one: .text at 0x00100000 and a PT_GNU_STACK with the stack size.
#   *.s  (smoke, stop)   hand-written assembly, one program each
#   t_*.c                C tests on guest_test.h; each must print "PASS <name>"
#   s_*.c                C programs the loader must STOP (exit 3) before they can pass
#   x_*.c                C programs that must FAIL (they prove a check can fail)
#   c_*.c                C programs the host must kill (SIGSEGV) after a data abort STOP line
#   f_*.c                C programs that never end by themselves: --frames must end them (exit 4)
#   b_*.c                f_ programs that need the boundary's input block: tests/run.sh runs them
#                        only under tests/boundary/t_input
# Usage: sh tests/guest/build.sh <out-dir>
set -eu
OUT=$(mkdir -p "${1:?usage: build.sh <out-dir>}" && cd "$1" && pwd)
cd "$(dirname "$0")"
NDK=${ANDROID_NDK:-$HOME/Tools/android-sdk/ndk/27.2.12479018}
CC=$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang
TARGET="--target=armv6k-none-eabi -mfpu=vfp -mfloat-abi=softfp -marm"
LINK="-nostdlib -static -fuse-ld=lld -Wl,-Ttext=0x100000,-n,--build-id=none"
asm() {  # <source.s> <out-name> <stack-size> [assembler flag]
  $CC $TARGET $LINK -Wl,-z,stack-size="$3" ${4:+"$4"} -o "$OUT/$2.elf" "$1"
}
asm smoke.s smoke 0x4000
asm stop.s stop 0x4000
asm smoke.s smoke-nostack 0     # the same program without a stack size: the loader must refuse it
asm panel.s panel 0x4000        # --lever 8's three sites (runtime/guest/main.cpp panel_patch)
# The same at the EUR and JPN rows' sites (runtime/guest/title.cpp: USA's +32 and -40).
asm panel.s panel-eur 0x4000 -Wa,-defsym,PANEL_SHIFT=32
asm panel.s panel-jpn 0x4000 -Wa,-defsym,PANEL_SHIFT=-40
# The C programs are independent of each other: one compile each, as many at once as
# tools/jobs.sh says (one after the other they were ~30 s of the guest area, the fixture stage's floor).
# rt.s first: its _start must be the first bytes of .text, at the entry address.
# -N puts code and data into one segment at 0x00100000: a C program has data, and the
# loader accepts only page-aligned segments.
# poll_yield.h: the programs with a copy of the game's poll loop link it at its address.
CFLAGS="-O1 -ffreestanding -fno-builtin -Wall -Wextra -Werror"
OBJ=$OUT/obj
mkdir -p "$OBJ"
"$CC" $TARGET -c rt.s -o "$OBJ/rt.o"
for src in rt_mem.c interp.c boots.c; do
  sh ../../tools/compile.sh "$CC" $TARGET $CFLAGS -c "$src" -o "$OBJ/${src%.c}.o"
done
export CC TARGET LINK OUT CFLAGS OBJ
for src in t_*.c s_*.c x_*.c c_*.c f_*.c b_*.c; do
  [ -e "$src" ] && printf '%s\n' "$src"
done | xargs -P "$(sh ../../tools/jobs.sh)" -n 1 sh -c '
  src=$1
  extra=""; case $src in *poll_yield*) extra="-Wl,--section-start=.pollsite=0x4946d8" ;; esac
  sh ../../tools/compile.sh "$CC" $TARGET $CFLAGS -c "$src" -o "$OBJ/${src%.c}.o" || exit 1
  exec "$CC" $TARGET $LINK -Wl,-N $extra -Wl,-z,stack-size=0x4000 \
    -o "$OUT/${src%.c}.elf" "$OBJ/rt.o" "$OBJ/${src%.c}.o" "$OBJ/rt_mem.o"
' sh
# t_poll_yield with its loop at the EUR and JPN rows' poll sites (runtime/guest/title.cpp: the
# resume 0x004946F8 and 0x004946B0, the branch 0x50C on as in USA's).
for row in eur:0x4946f8 jpn:0x4946b0; do
  $CC $TARGET $LINK -Wl,-N -Wl,--section-start=.pollsite="${row#*:}" -Wl,-z,stack-size=0x4000 \
    -o "$OUT/t_poll_yield-${row%%:*}.elf" "$OBJ/rt.o" "$OBJ/t_poll_yield.o" "$OBJ/rt_mem.o"
done
# All three images share the draw and counter. The poll site still moves.
for row in interp:0x494be4 interp-eur:0x494c04 interp-jpn:0x494bbc; do
  $CC $TARGET $LINK -Wl,-N -Wl,--section-start=.drawcall=0x416390 -Wl,--section-start=.draw=0x418b88 \
    -Wl,--section-start=.pollsite="${row#*:}" -Wl,--section-start=.vblanks=0x54cc3c -Wl,-z,stack-size=0x4000 \
    -o "$OUT/${row%%:*}.elf" "$OBJ/rt.o" "$OBJ/interp.o" "$OBJ/rt_mem.o"
done
# --boots' program (boots_patch) with the item call at the USA row's place.
$CC $TARGET $LINK -Wl,-N -Wl,--section-start=.itemcall=0x34d1ec -Wl,--section-start=.pollsite=0x494be4 \
  -Wl,--section-start=.saveblock=0x587958 -Wl,-z,stack-size=0x4000 \
  -o "$OUT/boots.elf" "$OBJ/rt.o" "$OBJ/boots.o" "$OBJ/rt_mem.o"
# The synthetic RomFS file tests/run.sh passes with --romfs: 0x3000 bytes, byte p is
# (p ^ (p >> 8)) & 0xFF. Our own pattern, generated here and never committed.
python3 -c 'import sys; open(sys.argv[1], "wb").write(bytes((p ^ (p >> 8)) & 0xFF for p in range(0x3000)))' "$OUT/romfs.bin"
# A RomFS level-3 image with a directory tree (romfs_tree.py), for the programs whose
# second line is "// romfs: tree"; romfs-tree.range holds its "<offset>:<size>".
python3 romfs_tree.py "$OUT/romfs-tree.bin" "$OUT/romfs-tree.range"
echo "GUEST FIXTURES: PASS $OUT"
