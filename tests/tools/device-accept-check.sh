#!/bin/sh
# Round 289: tools/device-accept.sh against a fake adb, stub builds and a scratch git checkout.
# Usage: sh tests/tools/device-accept-check.sh <scratch dir>   (last line: DEVICE ACCEPT CHECK: PASS <n> cases)
# The script under test is DA_SCRIPT (default tools/device-accept.sh); the mutation experiments point it at a copy.
# The fake adb (DA_ADB) answers from $FAKE and appends every call to $FAKE/calls.txt:
#   rr.txt, real-<k>.txt (else real.txt), logcat-app.txt / logcat-depth.txt (by the last `am start`),
#   exists (present: the run directory exists), guest-md5 (overrides the device's md5 of guest), code-md5.
set -u
case $1 in /*) W=$1 ;; *) W=$PWD/$1 ;; esac
here=$(cd "$(dirname "$0")/../.." && pwd)
SCRIPT=${DA_SCRIPT:-$here/tools/device-accept.sh}
n=0; bad=0
rm -rf "$W"; mkdir -p "$W"
FAKE=$W/fake; export FAKE

cat >"$W/adb" <<'EOF'
#!/bin/sh
[ "$1" = -s ] && shift 2
echo "$*" >>"$FAKE/calls.txt"
case $1 in
  devices) printf 'List of devices attached\nFAKE0001 device product:rk3568_u model:RG_DS\n' ;;
  install) exit 0 ;;
  push) mkdir -p "$FAKE/dev"; md5sum <"$2/guest" | cut -d' ' -f1 >"$FAKE/dev/guest-md5" ;;
  pull) f=$(basename "$2"); if [ -e "$FAKE/$f" ]; then cat "$FAKE/$f"; else cat "$FAKE/real.txt"; fi >"$3" ;;
  logcat) [ "$2" = -c ] && exit 0; cat "$FAKE/logcat-$(cat "$FAKE/mode" 2>/dev/null || echo app).txt" ;;
  shell)
    shift
    case $* in
      *runall.sh*) [ -e "$FAKE/hang-suite" ] && sleep 4 ;;
      *"--frames 60 > real-"*) [ -e "$FAKE/hang-real" ] && sleep 4 ;;
      *"[ -e"*) [ -e "$FAKE/exists" ] && echo EXISTS; echo ok ;;
      *"md5sum"*"/guest") if [ -e "$FAKE/guest-md5" ]; then cat "$FAKE/guest-md5"; else cat "$FAKE/dev/guest-md5"; fi ;;
      *"md5sum"*"code.elf") cat "$FAKE/code-md5" ;;
      *"cat "*"rr.txt") cat "$FAKE/rr.txt" ;;
      *"am start"*depthcheck*) echo depth >"$FAKE/mode" ;;
      *"am start"*) echo app >"$FAKE/mode" ;;
    esac ;;
esac
exit 0
EOF
chmod +x "$W/adb"

# a scratch checkout: one commit, the files the script reads, stub builds
R=$W/repo; mkdir -p "$R/build/import" "$R/build/guest"
printf 'elf\n' >"$R/build/import/code.elf"; printf 'guestbin\n' >"$R/build/guest/guest"
printf 'build/\n' >"$R/.gitignore"
# Under a git hook GIT_DIR and GIT_INDEX_FILE name the real repository: every git call here drops them,
# or `git init` would re-initialise that repository (core.bare=true in the shared config).
g() { env -u GIT_DIR -u GIT_INDEX_FILE -u GIT_WORK_TREE -u GIT_COMMON_DIR -u GIT_OBJECT_DIRECTORY git "$@"; }
g -C "$R" init -q . && g -C "$R" add -A && g -C "$R" -c user.name=t -c user.email=t@t commit -qm base
HEAD=$(g -C "$R" rev-parse HEAD)
cat >"$W/stage.sh" <<'EOF'
mkdir -p "$1" && cp "$DA_ROOT/build/guest/guest" "$1/guest" && echo hello >"$1/runall.sh" && echo "device-suite: STAGED $1 t 2 s 1 f 1 c 1 not-staged 3"
EOF
cat >"$W/appbuild.sh" <<'EOF'
mkdir -p "$1" && echo apk >"$1/oot3d.apk" && echo "APP BUILD: PASS $1/oot3d.apk"
EOF
cat >"$W/host.sh" <<'EOF'
cat "$FAKE/host.txt"
EOF
export DA_ADB=$W/adb DA_ROOT=$R DA_POLL=0 DA_WAIT=3 DA_BUILD="echo built >>'$W/built.txt'" DA_STAGE_CMD="sh '$W/stage.sh'" \
  DA_APP_BUILD="sh '$W/appbuild.sh'" DA_HOST_CMD="sh '$W/host.sh'"
unset ANDROID_SERIAL

good_state() {
  rm -rf "$FAKE" "$W/built.txt"; mkdir -p "$FAKE"; : >"$FAKE/calls.txt"
  { for g in t_a t_b s_c f_d c_e; do
      case $g in t_*) p=T;; s_*) p=S;; f_*) p=F;; c_*) p=C;; esac
      if [ $p = C ]; then echo "C $g killed=10/10 seccomp=10/10"; else echo "$p $g pass=10/10 seccomp=10/10"; fi
    done; echo DONE; } >"$FAKE/rr.txt"
  i=1; while [ $i -le 20 ]; do echo "guest: line $i"; i=$((i + 1)); done >"$FAKE/real.txt"
  echo "guest: net seccomp=on" >>"$FAKE/real.txt"; echo "guest: END after 60 frames" >>"$FAKE/real.txt"
  grep -v seccomp= "$FAKE/real.txt" >"$FAKE/host.txt"; echo "guest: net seccomp=off" >>"$FAKE/host.txt"
  md5sum <"$R/build/import/code.elf" | cut -d' ' -f1 >"$FAKE/code-md5"
  printf '12-10 I OOT3D  : START\n12-10 I OOT3D  : END ok: frames read 60, published 60, timeouts guest 0 app 0\n' >"$FAKE/logcat-app.txt"
  printf '12-10 I OOT3D  : DEPTHCHECK conversion 0: 16 of 16 parts exact\n' >"$FAKE/logcat-depth.txt"
}
OUTD=$W/out
run() { # run [args...]: LAST = output, RC = exit code
  rm -rf "$OUTD"
  RC=0; LAST=$(sh "$SCRIPT" "$HEAD" run1 --out "$OUTD" "$@" 2>&1) || RC=$?
}
ck() { # ck <name> <condition...>
  n=$((n + 1)); name=$1; shift
  if "$@"; then echo "ok:   $name"; else echo "FAIL: $name"; echo "$LAST" | sed 's/^/      /' | head -n 30; bad=$((bad + 1)); fi
}
has() { printf '%s\n' "$LAST" | grep -qxF -- "$1"; }
hasre() { printf '%s\n' "$LAST" | grep -qE -- "$1"; }
lines_le() { [ "$(printf '%s\n' "$LAST" | wc -l)" -le "$1" ]; }
rc_is() { [ "$RC" -eq "$1" ]; }
tails_le6() { printf '%s\n' "$LAST" | awk '/^(device-accept|DEVICE-ACCEPT): /{ if (k > 6) bad = 1; k = 0; next } { k++ } END { exit (bad || k > 6) }'; }
lines_short() { ! printf '%s\n' "$LAST" | awk 'length($0) > 230 { f = 1 } END { exit !f }'; }

good_state; run
ck "end to end: PASS, exit 0, the last line DEVICE-ACCEPT: PASS" has "DEVICE-ACCEPT: PASS"
ck "end to end: exit 0" rc_is 0
ck "end to end: seven step lines, all PASS" test "$(printf '%s\n' "$LAST" | grep -c '^device-accept: [a-z]* PASS ')" -eq 7
ck "end to end: the suite line gives the counts per group, its seconds and what was not staged" hasre '^device-accept: suite PASS t 2 s 1 f 1 c 1 programs 10/10, seccomp on, DONE \([0-9]+ s\); not staged 3$'
ck "end to end: the app line gives read and published" hasre '^device-accept: app PASS END ok: frames read 60, published 60, timeouts guest 0 app 0$'
ck "end to end: pushes stay under /data/local/tmp/oot3ds/run1, nothing is deleted or cleared" sh -c \
  "grep -E '^push ' '$FAKE/calls.txt' | grep -qv ' /data/local/tmp/oot3ds/run1/' && exit 1; ! grep -E 'rm |pm clear|fastboot|dev.okarina.game|oot3d.cci\$' '$FAKE/calls.txt' | grep -v 'romfs'"
ck "end to end: every adb shell call to the device's run goes through the three real runs" test "$(grep -c -- '--frames 60 > real-' "$FAKE/calls.txt")" -eq 3

# --plan and the arguments
RC=0; LAST=$(sh "$SCRIPT" "$HEAD" run1 --plan 2>&1) || RC=$?
ck "--plan prints PLAN: lines, exit 0, no device call" test "$RC" -eq 0 -a "$(printf '%s\n' "$LAST" | grep -c '^PLAN: ')" -eq 7
planat() { # planat <where>: --plan first, between, or last, with --out; paths may hold spaces
  case $1 in
    first) RC=0; LAST=$(sh "$SCRIPT" --plan "$HEAD" run1 2>&1) || RC=$? ;;
    middle) RC=0; LAST=$(sh "$SCRIPT" "$HEAD" --plan run1 2>&1) || RC=$? ;;
    last) RC=0; LAST=$(sh "$SCRIPT" --out "$W/po" "$HEAD" run1 --plan 2>&1) || RC=$? ;;
  esac
  test "$RC" -eq 0 -a "$(printf '%s\n' "$LAST" | grep -c '^PLAN: ')" -eq 7
}
for pos in first middle last; do ck "--plan in the position '$pos': PLAN lines, exit 0" planat $pos; done
RC=0; LAST=$(sh "$SCRIPT" "$HEAD" 2>&1) || RC=$?
ck "one positional argument: usage, exit 2" test "$RC" -eq 2
RC=0; LAST=$(sh "$SCRIPT" "$HEAD" 'bad run' 2>&1) || RC=$?
ck "a run name with a space is refused, exit 2" rc_is 2
RC=0; LAST=$(sh "$SCRIPT" 2>&1) || RC=$?
ck "no arguments: usage, exit 2" rc_is 2
good_state; RC=0; LAST=$(DA_ADB=/nonexistent/adb sh "$SCRIPT" "$HEAD" run1 --out "$OUTD" 2>&1) || RC=$?
ck "no adb: exit 2" rc_is 2

# the suite
good_state; sed -i 's|^T t_a pass=10/10|T t_a pass=9/10|' "$FAKE/rr.txt"; run
ck "a 9/10 suite line: FAIL suite with its seconds, exit 1" hasre '^device-accept: suite FAIL 1 of 5 programs not 10/10, first t_a pass=9/10 seccomp=10/10 \([0-9]+ s\); not staged 3$'
ck "a 9/10 suite line: the last line names suite, real and the app still ran" has "DEVICE-ACCEPT: FAIL suite"
good_state; sed -i 's|seccomp=10/10|seccomp=9/10|;2q' "$FAKE/rr.txt"; echo DONE >>"$FAKE/rr.txt"; run
ck "seccomp 9/10 fails the suite" hasre '^device-accept: suite FAIL '
good_state; sed -i '$d' "$FAKE/rr.txt"; run
ck "DONE missing (no timeout): FAIL suite names the program lines and the seconds" hasre '^device-accept: suite FAIL no DONE after [0-9]+ s \(adb exit 0\): rr.txt has 5 program lines; not staged 3$'
good_state; sed -i '1i FAILRUN t_a run3 rc=1 x' "$FAKE/rr.txt"; run
ck "a FAILRUN line fails the suite, with its seconds" hasre '^device-accept: suite FAIL 1 FAILRUN lines \([0-9]+ s\)'
# the time limit: the suite hangs past DA_LONG with rr.txt cut short, and a FAILRUN line in it must not hide that
good_state; touch "$FAKE/hang-suite"; sed -i '1i FAILRUN t_a run1 rc=137 x' "$FAKE/rr.txt"; sed -i '$d' "$FAKE/rr.txt"
DA_LONG=1 run
ck "the suite's time limit: FAIL suite timeout after <s> s with the program lines and no DONE (before FAILRUN)" hasre '^device-accept: suite FAIL timeout after [0-9]+ s: rr.txt has 5 program lines, no DONE; not staged 3$'
ck "the suite's time limit: exit 1, the last line names suite" has "DEVICE-ACCEPT: FAIL suite"
good_state; sed -i '1i FAILRUN t_a run1 rc=1 x' "$FAKE/rr.txt"; sed -i 's|^T t_b pass=10/10|T t_b pass=9/10|' "$FAKE/rr.txt"; run
ck "FAILRUN comes before a line below 10/10" hasre '^device-accept: suite FAIL 1 FAILRUN lines '


# the real program
good_state; touch "$FAKE/hang-real"; DA_LONG=1 run
ck "a real run past its time limit: FAIL real, timeout after <s> s" hasre '^device-accept: real FAIL timeout after [0-9]+ s: real run 1 did not end$'
good_state; sed 's/line 5$/line 5 x/' "$FAKE/real.txt" >"$FAKE/real-2.txt"; run
ck "differing device logs: FAIL real" has "device-accept: real FAIL the three device logs differ"
good_state; sed -i 's/line 15$/line 15 other/' "$FAKE/host.txt"; run
ck "host and device last 13 lines differ: FAIL real" has "device-accept: real FAIL last 13 lines differ from the host run:"
good_state; grep -v 'net seccomp=on' "$FAKE/real.txt" >"$FAKE/real-3.txt"; run
ck "a log without seccomp=on: FAIL real" has "device-accept: real FAIL run 3 lacks guest: net seccomp=on"
good_state; echo deadbeef >"$FAKE/code-md5"; run
ck "another code.elf on the device: FAIL real" hasre '^device-accept: real FAIL code.elf md5 host '
good_state; echo deadbeef >"$FAKE/guest-md5"; run
ck "another guest on the device: FAIL stage, then SKIP suite and real" has "DEVICE-ACCEPT: FAIL stage suite real"

# the app and the depth check
good_state; printf '12-10 I OOT3D  : END ok: frames read 60, published 59, timeouts guest 0 app 0\n' >"$FAKE/logcat-app.txt"; run
ck "END with read != published: FAIL app" hasre '^device-accept: app FAIL END is not .ok, read N, published N. \(read 60, published 59\)$'
good_state; printf '12-10 I OOT3D  : END ok: frames read 60, published 60, timeouts guest 1 app 0\n' >"$FAKE/logcat-app.txt"; run
ck "a timeout in the END line: FAIL app" hasre "^device-accept: app FAIL no 'timeouts guest 0 app 0'"
good_state; printf '12-10 I OOT3D  : START\n' >"$FAKE/logcat-app.txt"; run
ck "no END line: FAIL app after the bounded wait, worded as a timeout" hasre '^device-accept: app FAIL timeout after 3 s: no END line$'
good_state; printf '12-10 I OOT3D  : DEPTHCHECK conversion 0: 15 of 16 parts exact\n' >"$FAKE/logcat-depth.txt"; run
ck "a wrong depthcheck line: FAIL depthcheck" has "device-accept: depthcheck FAIL 12-10 I OOT3D  : DEPTHCHECK conversion 0: 15 of 16 parts exact"
good_state; printf '12-10 I OOT3D  : DEPTHCHECK conversion 1: 16 of 16 parts exact\n' >"$FAKE/logcat-depth.txt"; run
ck "conversion 1, even all parts exact: FAIL depthcheck" hasre '^device-accept: depthcheck FAIL '
good_state; printf '12-10 I OOT3D  : DEPTHCHECK conversion 0: 16 of 16 parts exact (1990 ms)\n' >"$FAKE/logcat-depth.txt"; run
ck "the device's line with a trailing (<n> ms): depthcheck PASS" has "device-accept: depthcheck PASS conversion 0: 16 of 16 parts exact"
for tail in 'exact (x ms)' 'exact later' 'exact (12 ms) more' 'exact ()' 'exact (1990 ms'; do
  good_state; printf '12-10 I OOT3D  : DEPTHCHECK conversion 0: 16 of 16 parts %s\n' "$tail" >"$FAKE/logcat-depth.txt"; run
  ck "depthcheck line ending '$tail': FAIL" hasre '^device-accept: depthcheck FAIL '
done
good_state; printf '12-10 I OOT3D  : DEPTHCHECK conversion 0: 16 of 16 parts exact\n12-10 I OOT3D  : DEPTHCHECK conversion 1: 3 of 16 parts exact\n' >"$FAKE/logcat-depth.txt"; run
ck "a good line and another conversion's line: FAIL depthcheck" hasre '^device-accept: depthcheck FAIL '
ck "a wrong depthcheck line: exit 1, last line names it" has "DEVICE-ACCEPT: FAIL depthcheck"

# stage refusals and the commit step
good_state; : >"$FAKE/exists"; run
ck "an existing run directory: FAIL stage, SKIP suite and real, exit 1, nothing pushed" has "DEVICE-ACCEPT: FAIL stage suite real"
ck "an existing run directory: no push, no mkdir on the device" sh -c "! grep -qE '^push |mkdir' '$FAKE/calls.txt'"
ck "a SKIP is named SKIP and the run is not PASS" hasre '^device-accept: suite SKIP '
good_state; echo dirty >"$R/stray.txt"; run
ck "a dirty tree: FAIL commit, exit 2" rc_is 2
ck "a dirty tree: nothing built, nothing on the device" sh -c "[ ! -e '$W/built.txt' ] && ! grep -qE '^push |mkdir|install' '$FAKE/calls.txt'"
ck "a dirty tree: the last line names commit" has "DEVICE-ACCEPT: FAIL commit"
rm -f "$R/stray.txt"
good_state; HEAD0=$HEAD; HEAD=0123456789abcdef0123456789abcdef01234567; run; HEAD=$HEAD0
ck "another HEAD: FAIL commit, exit 2" rc_is 2

# the 25-line cap: four steps fail with long tails
good_state
{ i=1; while [ $i -le 30 ]; do echo "FAILRUN t_x$i run1 rc=1"; i=$((i + 1)); done; echo DONE; } >"$FAKE/rr.txt"
sed 's/line 5$/line 5 x/' "$FAKE/real.txt" >"$FAKE/real-2.txt"
i=1; while [ $i -le 40 ]; do echo "12-10 I OOT3D  : FAIL line $i"; i=$((i + 1)); done >"$FAKE/logcat-app.txt"
i=1; while [ $i -le 40 ]; do echo "12-10 I OOT3D  : DEPTHCHECK bad $i"; i=$((i + 1)); done >"$FAKE/logcat-depth.txt"
run
ck "four long failures: at most 25 lines" lines_le 25
ck "four long failures: no FAIL prints more than 6 tail lines" tails_le6
ck "four long failures: the last line still names every failed step" has "DEVICE-ACCEPT: FAIL suite real app depthcheck"
ck "four long failures: exit 1" rc_is 1
# every step fails at once but the commit: long logs, 500-character lines, stray carriage returns, no final newline
long() { awk -v p="$1" 'BEGIN{ for (i = 1; i <= 40; i++) { l = p " " i " "; for (j = 0; j < 50; j++) l = l "0123456789"; printf "%s\r\n", l } printf "last no newline" }'; }
good_state
long FAILRUN >"$FAKE/rr.txt"; sed 's/line 5$/line 5 x/' "$FAKE/real.txt" >"$FAKE/real-2.txt"
long 12-10-I-OOT3D-FAIL >"$FAKE/logcat-app.txt"; long 12-10-DEPTHCHECK-bad >"$FAKE/logcat-depth.txt"
run
ck "four 500-character, 40-line failures: at most 25 lines" lines_le 25
ck "four 500-character, 40-line failures: no line over 230 characters" lines_short
ck "four 500-character, 40-line failures: the last line names all four" has "DEVICE-ACCEPT: FAIL suite real app depthcheck"
good_state; long BUILD >"$FAKE/build-log.txt"; DA_BUILD="cat '$FAKE/build-log.txt'; exit 1" run; DA_BUILD="echo built >>'$W/built.txt'"
ck "a failed build with a 40-line log: at most 25 lines, five SKIPs" test "$(printf '%s\n' "$LAST" | wc -l)" -le 25 -a "$(printf '%s\n' "$LAST" | grep -c ' SKIP ')" -eq 5
good_state; long STAGE >"$FAKE/stage-log.txt"; printf 'cat "%s"; exit 1\n' "$FAKE/stage-log.txt" >"$W/stagefail.sh"; DA_STAGE_CMD="sh '$W/stagefail.sh'" run; DA_STAGE_CMD="sh '$W/stage.sh'"
ck "a failed staging with a 40-line log: at most 25 lines" lines_le 25

# A git hook's environment (GIT_DIR, GIT_INDEX_FILE of a worktree) must not reach the scratch repository:
# run this whole check under it, against a scratch victim repository, never the real one.
if [ -z "${DA_NESTED:-}" ]; then
  V=$W/victim; g init -q "$V" && g -C "$V" -c user.name=t -c user.email=t@t commit -q --allow-empty -m v &&
    g -C "$V" worktree add -q "$W/victim-wt" -b wt >/dev/null 2>&1
  VG=$V/.git/worktrees/victim-wt
  before=$(md5sum <"$VG/index" 2>/dev/null; g -C "$V" config core.bare)
  NRC=0; LAST=$(GIT_DIR=$VG GIT_INDEX_FILE=$VG/index DA_NESTED=1 sh "$0" "$W/nested" 2>&1 | tail -n 3) || NRC=$?
  after=$(md5sum <"$VG/index" 2>/dev/null; g -C "$V" config core.bare)
  ck "under GIT_DIR/GIT_INDEX_FILE of another repository the check passes" has "DEVICE ACCEPT CHECK: PASS $n cases"
  ck "that repository keeps core.bare false and its index" test "$before" = "$after" -a "$(g -C "$V" config core.bare)" = false
fi

echo "DEVICE ACCEPT CHECK: $([ $bad -eq 0 ] && echo PASS || echo FAIL) $n cases"
[ $bad -eq 0 ]
