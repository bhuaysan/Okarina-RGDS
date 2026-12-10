#!/bin/sh
# Stages the synthetic guest programs for a run on the RG DS (the oot-orchestrate skill's
# briefs/device.md, step 4). Everything a program needs comes from its source, the way
# tests/guest/run.sh reads it, so the device run cannot drift from the host suite:
#   s_<name>.c  first line "// expect-stop: <text>"        -> expect.lst  <name>|<text>
#   f_<name>.c  first line "// frames: <n>", second line
#               "// romfs: tree" (optional)                -> frames.lst  <name>|<n>|<tree or empty>
#   any         "// save-file: / save-link: / save-fifo:"  -> save.lst    <name>|<file>|<link>|<fifo>
#   any         "// title: <row>" (a line of its own, anywhere
#               in the source)                             -> title.lst  <name>|<row>
#   <name>.input next to the source                        -> copied, passed as --input-script
# The host runs every program as `--title usa` (tests/guest/run-one.sh); the programs that need
# that row (the poll site, cfg:u's region and language) carry "// title: usa" and get it here too.
# b_* (needs the app's boundary) and x_* (the host's self-check of CHECK) are not staged: they are
# named in nostage.lst and counted on the STAGED line as "not-staged <n>", so that "not run on the
# device" never reads as passed. The host's extra runs of a program (t_cfg_title per row, the
# t_poll_yield-eur/jpn variants, the no-row stops) are not staged either.
#
# Usage: sh tools/device-suite.sh <stage-dir> [guest-build-dir (default build/guest)]
# Then:  adb push <stage-dir> /data/local/tmp/oot3ds/<run>   (a fresh <run> each time)
#        adb shell "sh /data/local/tmp/oot3ds/<run>/runall.sh"   (REPS=<n> for fewer than 10)
#        adb shell "cat /data/local/tmp/oot3ds/<run>/rr.txt"
# Prints "device-suite: STAGED <dir> t <n> s <n> f <n> c <n> not-staged <n>" or "device-suite: ERROR <what>".
set -eu
abs() { case $1 in /*) echo "$1" ;; *) echo "$PWD/$1" ;; esac; }  # before the cd below
[ -n "${1:-}" ] && set -- "$(abs "$1")" "${2:+$(abs "$2")}"
[ -n "${SRC:-}" ] && SRC=$(abs "$SRC")
cd "$(dirname "$0")/.."
err() { echo "device-suite: ERROR $*"; exit 2; }
OUT=${1:-}
[ -n "$OUT" ] || err "usage: sh tools/device-suite.sh <stage-dir> [guest-build-dir]"
B=${2:-build/guest}
SRC=${SRC:-tests/guest}  # the program sources; tests/tools points it at synthetic ones
[ -e "$OUT" ] && err "$OUT exists; stage into a new directory"
for f in guest romfs.bin romfs-tree.bin romfs-tree.range; do
  [ -e "$B/$f" ] || err "no $B/$f (run sh tools/build-guest.sh and sh tests/guest/build.sh $B)"
done
mkdir -p "$OUT"
cp "$B/guest" "$B/romfs.bin" "$B/romfs-tree.bin" "$B/romfs-tree.range" "$OUT/"
cp tools/device-runall.sh "$OUT/runall.sh"
: >"$OUT/expect.lst"; : >"$OUT/frames.lst"; : >"$OUT/save.lst"; : >"$OUT/title.lst"; : >"$OUT/nostage.lst"
nt=0; ns=0; nf=0; nc=0; nn=0
for src in "$SRC"/b_*.c "$SRC"/x_*.c; do
  [ -e "$src" ] || continue
  basename "$src" .c >>"$OUT/nostage.lst"; nn=$((nn+1))
done
for src in "$SRC"/t_*.c "$SRC"/s_*.c "$SRC"/f_*.c "$SRC"/c_*.c; do
  [ -e "$src" ] || continue
  n=$(basename "$src" .c)
  [ -e "$B/$n.elf" ] || err "no $B/$n.elf for $src (run sh tests/guest/build.sh $B)"
  cp "$B/$n.elf" "$OUT/"
  if [ -e "$SRC/$n.input" ]; then cp "$SRC/$n.input" "$OUT/"; fi
  case $n in
    s_*) want=$(sed -n '1s|^// expect-stop: ||p' "$src")
         [ -n "$want" ] || err "$src has no first-line '// expect-stop: <text>'"
         printf '%s|%s\n' "$n" "$want" >>"$OUT/expect.lst"; ns=$((ns+1)) ;;
    f_*) fr=$(sed -n '1s|^// frames: \([0-9][0-9]*\)$|\1|p' "$src")
         [ -n "$fr" ] || err "$src has no first-line '// frames: <n>'"
         tree=; if [ "$(sed -n '2p' "$src")" = "// romfs: tree" ]; then tree=tree; fi
         printf '%s|%s|%s\n' "$n" "$fr" "$tree" >>"$OUT/frames.lst"; nf=$((nf+1)) ;;
    t_*) nt=$((nt+1)) ;;
    c_*) nc=$((nc+1)) ;;
  esac
  sf=$(sed -n 's|^// save-file: ||p' "$src" | head -n 1)
  sl=$(sed -n 's|^// save-link: ||p' "$src" | head -n 1)
  sp=$(sed -n 's|^// save-fifo: ||p' "$src" | head -n 1)
  ti=$(sed -n 's|^// title: \([a-z][a-z]*\)$|\1|p' "$src" | head -n 1)
  if [ -n "$ti" ]; then printf '%s|%s\n' "$n" "$ti" >>"$OUT/title.lst"; fi
  if [ -n "$sf$sl$sp" ]; then printf '%s|%s|%s|%s\n' "$n" "$sf" "$sl" "$sp" >>"$OUT/save.lst"; fi
done
echo "device-suite: STAGED $OUT t $nt s $ns f $nf c $nc not-staged $nn"
