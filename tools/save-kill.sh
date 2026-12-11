#!/bin/sh
# Kills a guest run at every step of its save changes and commits, and checks that the next run
# finds exactly the files of the last commit - never a mix of an old and a new file set
# (runtime/hle/ipc_fs.cpp, the commit; ROADMAP item 124). For n = 1, 2, ... the writer runs on a
# fresh copy of the seed with OOT3D_FS_KILL_AT=n: the guest prints "guest: FS KILL <n> <step>"
# and kills itself (SIGKILL, exit 137) at its n-th step. Then the next run (a short run of the
# reader arguments on the same --save-dir) undoes what was uncommitted, and the save directory
# must be S_c: the one the uninterrupted writer leaves after c commits, c the number of
# "committed" steps up to n. S_c is taken where it is unambiguous - the run killed at the step
# "undo removed" of commit c, before any next run - and the run killed at "committed" must find
# it too. Where uncommitted files wait, the next run itself is killed at each of its own steps
# first ("recover aside", "recovered"), then run in full. The first n that kills nothing ends the
# loop: that run must end as WRITER_END says, and its save directory is the last S_c.
#
# Usage: sh tools/save-kill.sh <work-dir> <seed-dir or -> <writer.args> <reader.args>
#   *.args   the guest's arguments, one per line, the image first (no --save-dir: added here)
#   env      GUEST (the guest binary, default build/guest/guest), SECS (each run's limit, 120),
#            WRITER_END (a grep -E pattern the writer's uninterrupted log must hold),
#            DEVICE=1 on the RG DS: the guest runs as "timeout -s KILL $SECS $GUEST <args>"
#            (Android's sh and toybox), on the host through tools/run-guest.sh
# Prints "SAVE-KILL: PASS <n> steps, <c> commits, <r> recovery kills" or "SAVE-KILL: FAIL <what>".
set -u
W=${1:?usage: save-kill.sh <work-dir> <seed-dir|-> <writer.args> <reader.args>}
SEED=${2:?} WA=${3:?} RA=${4:?}
GUEST=${GUEST:-build/guest/guest}
SECS=${SECS:-120}
fail() { echo "SAVE-KILL: FAIL $*"; exit 1; }
if command -v sha256sum >/dev/null 2>&1; then SUM=sha256sum; else SUM=md5sum; fi
[ -f "$WA" ] && [ -f "$RA" ] || fail "no $WA or $RA"
[ "$SEED" = - ] || [ -d "$SEED" ] || fail "no seed directory $SEED"
rm -rf "$W" && mkdir -p "$W" || fail "cannot make $W"

run() {  # run <args-file> <save-dir> <log> [kill-at]: the guest; its exit code
  list=$1 sd=$2 log=$3 at=${4:-0}
  set --
  while IFS= read -r a || [ -n "$a" ]; do set -- "$@" "$a"; done <"$list"
  set -- "$@" --save-dir "$sd"
  if [ -n "${DEVICE:-}" ]; then
    OOT3D_FS_KILL_AT=$at timeout -s KILL "$SECS" "$GUEST" "$@" >"$log" 2>&1
  else
    image=$1; shift
    OOT3D_FS_KILL_AT=$at sh tools/run-guest.sh "$image" "$SECS" "$GUEST" "$@" >"$log" 2>&1
  fi
}
seed() {  # a fresh save directory from the seed
  rm -rf "$1" && mkdir -p "$1" || fail "cannot make $1"
  if [ "$SEED" != - ]; then cp -R "$SEED"/. "$1"/ || fail "cannot copy the seed"; fi
}
snap() {  # the save directory's entries, then each save file's name and checksum
  ls -A "$1"
  if [ -d "$1/savedata" ]; then
    for f in $(ls -A "$1/savedata"); do printf '%s ' "$f"; $SUM <"$1/savedata/$f"; done
  fi
}
killed() {  # killed <log> <n>: the step the run was killed at, or nothing
  sed -n "s/^guest: FS KILL $2 //p" "$1" | head -n 1
}

# S_0: the seed, as the next run leaves it.
seed "$W/sd"
run "$RA" "$W/sd" "$W/next0.log"
snap "$W/sd" >"$W/S0"
c=0 n=0 r=0 pending=
while :; do
  n=$((n + 1))
  [ $n -le 500 ] || fail "more than 500 steps"
  seed "$W/sd"
  run "$WA" "$W/sd" "$W/w$n.log" $n; rc=$?
  step=$(killed "$W/w$n.log" $n)
  if [ -z "$step" ]; then
    grep -aEq "${WRITER_END:-.}" "$W/w$n.log" || fail "the writer's uninterrupted run (exit $rc) does not end as '${WRITER_END:-}': $(tail -n 2 "$W/w$n.log")"
    [ -z "$pending" ] || fail "the writer ended between a commit's 'committed' and 'undo removed'"
    run "$RA" "$W/sd" "$W/next$n.log"
    snap "$W/sd" >"$W/X$n"
    cmp -s "$W/X$n" "$W/S$c" || fail "the uninterrupted writer's save directory is not S$c: $(diff "$W/S$c" "$W/X$n" | head -n 6 | tr '\n' ' ')"
    break
  fi
  [ "$rc" -eq 137 ] || fail "step $n ($step): exit $rc, not 137 (SIGKILL)"
  case $step in
    "undo removed")
      [ "$pending" = $((c + 1)) ] || fail "step $n: 'undo removed' without its 'committed'"
      c=$((c + 1)) pending=
      # clean: nothing beside savedata/ to undo; the killed run's view of the archive
      # (savedata.work, runtime/hle/ipc_fs.cpp) is no undo - the next start removes it
      snap "$W/sd" | grep -vx savedata.work >"$W/U"
      cmp -s "$W/U" "$W/S$c" ||
        fail "step $n: after 'undo removed' the save directory is not what the next run found after 'committed': $(diff "$W/S$c" "$W/U" | head -n 6 | tr '\n' ' ')" ;;
    committed) pending=$((c + 1)) ;;
  esac
  want=$c; [ -n "$pending" ] && want=$pending
  if [ -d "$W/sd/savedata.undo" ]; then   # uncommitted files: kill the next run at its steps
    for k in 1 2; do
      rm -rf "$W/rk" && cp -R "$W/sd" "$W/rk" || fail "cannot copy $W/sd"
      run "$RA" "$W/rk" "$W/r$n.$k.log" $k
      [ -n "$(killed "$W/r$n.$k.log" $k)" ] || fail "step $n: the next run has no recovery step $k to kill"
      r=$((r + 1))
      run "$RA" "$W/rk" "$W/rn$n.$k.log"
      snap "$W/rk" >"$W/RX"
      cmp -s "$W/RX" "$W/S$want" ||
        fail "killed at step $n ($step), the next run killed at its step $k: the run after it found a save directory that is not S$want: $(diff "$W/S$want" "$W/RX" | head -n 6 | tr '\n' ' ')"
    done
  fi
  run "$RA" "$W/sd" "$W/next$n.log"
  snap "$W/sd" >"$W/X$n"
  if [ -f "$W/S$want" ]; then
    cmp -s "$W/X$n" "$W/S$want" ||
      fail "killed at step $n ($step): the next run found a save directory that is not S$want: $(diff "$W/S$want" "$W/X$n" | head -n 6 | tr '\n' ' ')"
  else
    cp "$W/X$n" "$W/S$want"   # a commit's S, first seen at its "committed": "undo removed" checks it
  fi
  [ "$step" = committed ] && [ "$want" -gt 0 ] && cmp -s "$W/S$want" "$W/S$((want - 1))" &&
    fail "step $n: commit $want changed nothing the next run sees"
done
[ $c -ge 1 ] || fail "the writer made no commit"
echo "SAVE-KILL: PASS $((n - 1)) steps, $c commits, $r recovery kills"
