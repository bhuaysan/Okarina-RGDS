#!/bin/sh
# Runs one synthetic guest program (t_, s_, x_, c_ or f_ <name>) as tests/guest/run.sh's verdict
# loops expect: its log goes to $FIX/guest-<name>.txt, the guest's exit code to
# $FIX/guest-<name>.rc. It judges nothing; run.sh reads both back in its old order. Each program
# has its own log, rc file and save directory (save_dir), so any number of these run at once.
# Usage (from the repository root, FIX and ROMFS set): sh tests/guest/run-one.sh <name>
. tests/guest/save_dir.sh
tname=$1
src=tests/guest/$tname.c
out=$FIX/guest-$tname.txt
rm -f "$FIX/guest-$tname.rc"
# Every program runs as the USA Rev 1 row (--title usa, runtime/guest/title.h): its own hash is in
# no row, and the programs that carry the poll site or ask cfg:u for the region or the language
# need one, as the game had before item 145.
run() { sh tools/run-guest.sh "$FIX/guest/$tname.elf" 30 "$FIX/guest/guest" --title usa "$@" >"$out" 2>&1; }
inp=
[ -e "tests/guest/$tname.input" ] && inp=tests/guest/$tname.input
case $tname in
  t_*)
    run --romfs "$ROMFS" --save-dir "$(save_dir "$tname" "$src")"; rc=$? ;;
  s_*)
    [ -n "$(sed -n '1s|^// expect-stop: ||p' "$src")" ] || exit 0  # run.sh names the missing line
    if [ -n "$inp" ]; then run --romfs "$ROMFS" --save-dir "$(save_dir "$tname" "$src")" --input-script "$inp"; rc=$?
    else run --romfs "$ROMFS" --save-dir "$(save_dir "$tname" "$src")"; rc=$?; fi ;;
  x_*)  # a save folder of its own, like every other kind: the default (build/save) is one folder
        # for all of them, and the guest takes its lock (ipc_fs.cpp fs_save_lock) for the whole run,
        # so with the programs side by side a slow holder made the next ones stop by "another guest
        # works in --save-dir" (exit 2) after 4 s
    run --save-dir "$(save_dir "$tname" "$src")"; rc=$? ;;
  c_*)  # no core file: qemu would write one into the working directory
    sd=$(save_dir "$tname" "$src")
    if [ -n "$inp" ]; then (ulimit -c 0; run --save-dir "$sd" --input-script "$inp"); rc=$?
    else (ulimit -c 0; run --save-dir "$sd"); rc=$?; fi ;;
  f_*)
    n=$(sed -n '1s|^// frames: \([0-9][0-9]*\)$|\1|p' "$src")
    [ -n "$n" ] || exit 0  # run.sh names the missing line
    romfs=$ROMFS
    if [ "$(sed -n '2p' "$src")" = "// romfs: tree" ]; then
      romfs="$FIX/guest/romfs-tree.bin:$(cat "$FIX/guest/romfs-tree.range")"
    fi
    save=$(save_dir "$tname" "$src")
    if [ -n "$inp" ]; then run --romfs "$romfs" --save-dir "$save" --frames "$n" --input-script "$inp"; rc=$?
    else run --romfs "$romfs" --save-dir "$save" --frames "$n"; rc=$?; fi ;;
  *) echo "run-one.sh: no rule for $tname" >&2; exit 2 ;;
esac
echo "$rc" >"$FIX/guest-$tname.rc"
