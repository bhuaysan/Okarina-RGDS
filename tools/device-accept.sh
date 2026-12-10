#!/bin/sh
# Round 289: the standard device run of briefs/device.md ("Steps" 1-5, "The app" 1-3 and 6) as one
# foreground script. Steps 1-6 there need no judgment between them; the screens, the measurement
# and the acceptance pack stay by hand.
#
# Usage: sh tools/device-accept.sh <commit> <run> [--out <dir>] [--plan]
#   <commit>  HEAD must be it and the tree clean (else FAIL commit, exit 2, nothing built)
#   <run>     the new directory /data/local/tmp/oot3ds/<run> (must not exist)
#   --out     the full logs (default build/accept/<run>/logs); stdout never carries them
#   --plan    print the order of the calls (PLAN: lines), exit 0, the device untouched
# Every step ends in one line "device-accept: <step> PASS <numbers>" or "device-accept: <step> FAIL
# <what>" (+ at most 6 tail lines of at most 200 characters); the last line is DEVICE-ACCEPT: PASS | FAIL <steps>.
# At most 25 lines in all. A step that cannot run after a failed one is SKIP; a run with a SKIP is
# not a PASS. Exit 0 PASS, 1 FAIL, 2 a missing prerequisite, a wrong argument, or FAIL commit.
# Device rules (AGENTS.md section 1): pushes only below /data/local/tmp/oot3ds/<run>, nothing is
# deleted there, no pm clear, never dev.okarina.game or oot3d.cci, every adb call has a timeout and
# every wait is a bounded poll. A step that ends by its time limit says "timeout after <s> s".
# Arguments: <commit> <run> and, anywhere among them, --out <dir> and --plan.
# Environment (the tests' own): DA_ADB (adb), DA_ROOT (the checkout), DA_POLL (poll seconds, 5),
# DA_TO (an adb call's timeout, 60), DA_LONG (a suite or program run's, 1800), DA_WAIT (the app's wait, 120),
# DA_BUILD / DA_STAGE_CMD / DA_APP_BUILD / DA_HOST_CMD (stand-ins for the build, the staging, the app
# build and the host run of the real program), DA_ROM, ROMFS_RANGE (as device-measure.sh).
ADB=${DA_ADB:-$HOME/Tools/android-sdk/platform-tools/adb}
ROOT=${DA_ROOT:-$(cd "$(dirname "$0")/.." && pwd)}
POLL=${DA_POLL:-5}; TO=${DA_TO:-60}; LONG=${DA_LONG:-1800}; WAIT=${DA_WAIT:-120}
D=/data/local/tmp/oot3ds; APP=dev.okarina.app
usage() { echo "usage: sh tools/device-accept.sh <commit> <run> [--out <dir>] [--plan]" >&2; exit 2; }
# --plan and --out may stand anywhere; the other two words are <commit> and <run>, in that order.
COMMIT=; RUN=; OUT=; PLAN=0
while [ $# -gt 0 ]; do
  case $1 in
    --out) [ $# -ge 2 ] || usage; OUT=$2; shift 2 ;;
    --plan) PLAN=1; shift ;;
    -*) usage ;;
    *) if [ -z "$COMMIT" ]; then COMMIT=$1; elif [ -z "$RUN" ]; then RUN=$1; else usage; fi; shift ;;
  esac
done
[ -n "$COMMIT" ] && [ -n "$RUN" ] || usage
case $RUN in ''|.*|*[!A-Za-z0-9._-]*) echo "device-accept: <run> takes letters, digits . _ - only" >&2; exit 2 ;; esac
case $COMMIT in ''|*[!0-9a-f]*) echo "device-accept: <commit> is a hex hash" >&2; exit 2 ;; esac
if [ "$PLAN" -eq 1 ]; then
  cat <<EOF
PLAN: 1 commit    git rev-parse HEAD = $COMMIT; git status --porcelain empty
PLAN: 2 build     sh tools/build-guest.sh; sh tests/guest/build.sh build/guest
PLAN: 3 stage     sh tools/device-suite.sh <tmp>/stage; adb shell [ -e $D/$RUN ] must fail; mkdir; push to $D/$RUN; md5 of guest
PLAN: 4 suite     adb shell chmod 755 guest; sh runall.sh (10x, limit ${LONG} s); read rr.txt: DONE last, no FAILRUN, 10/10
PLAN: 5 real      md5 of $D/code.elf; 3x guest --frames 60 (real-1..3.txt); logs identical; last 13 lines = host run's
PLAN: 6 app       sh app/build.sh <out>/app; adb install -r; am start -n $APP/.Main --ei frames 60; wait for END
PLAN: 7 depthcheck am start --ei depthcheck 1; wait for the DEPTHCHECK line
EOF
  exit 0
fi
[ -x "$ADB" ] || { echo "device-accept: no adb at $ADB" >&2; exit 2; }
devs=$("$ADB" devices -l 2>/dev/null | awk 'NR>1 && $2=="device"')
if [ -n "${ANDROID_SERIAL:-}" ]; then
  SER=$ANDROID_SERIAL
  printf '%s\n' "$devs" | awk -v s="$SER" '$1==s{f=1} END{exit !f}' || { echo "device-accept: ANDROID_SERIAL=$SER is not an attached device" >&2; exit 2; }
else
  cand=$(printf '%s\n' "$devs" | grep rk3568_u || true)
  cnt=$(printf '%s' "$cand" | grep -c . || true)
  [ "$cnt" -eq 1 ] || { echo "device-accept: $cnt rk3568_u devices attached; set ANDROID_SERIAL" >&2; exit 2; }
  SER=$(printf '%s\n' "$cand" | awk '{print $1}')
fi
cd "$ROOT" || exit 2
[ -n "$OUT" ] || OUT=build/accept/$RUN/logs
mkdir -p "$OUT" || exit 2
TMP=$(mktemp -d) || exit 2
trap 'rm -rf "$TMP"' EXIT
ad() { timeout "$TO" "$ADB" -s "$SER" "$@"; }
adl() { timeout "$LONG" "$ADB" -s "$SER" "$@"; }
if [ "$POLL" -gt 0 ]; then tries=$((WAIT / POLL + 1)); else tries=$((WAIT + 1)); fi

# ---- the report: one line per step, a bounded tail on a failure, a 25-line cap ------------------
NL=0; IDX=0; BAD=
say() { printf '%s\n' "$1" | head -n 1 | cut -c1-220; NL=$((NL + 1)); }
pass() { IDX=$((IDX + 1)); say "device-accept: $1 PASS $2"; }
fail() { # fail <step> <what> [logfile]: the tail is cut so that every later step and the last line still fit
  IDX=$((IDX + 1)); BAD="$BAD $1"; say "device-accept: $1 FAIL $2"
  if [ -n "${3:-}" ] && [ -s "$3" ]; then
    k=$((25 - NL - (7 - IDX) - 1)); [ "$k" -le 6 ] || k=6
    if [ "$k" -gt 0 ]; then # what is printed is what is counted (awk's NR counts a last line without a newline too)
      tail -n "$k" "$3" | tr -d '\r' | cut -c1-200 | head -n "$k" >"$TMP/tail.txt"
      cat "$TMP/tail.txt"; NL=$((NL + $(awk 'END { print NR }' "$TMP/tail.txt")))
    fi
  fi
}
skip() { IDX=$((IDX + 1)); BAD="$BAD $1"; say "device-accept: $1 SKIP $2"; }
finish() {
  if [ -z "$BAD" ]; then say "DEVICE-ACCEPT: PASS"; exit 0; fi
  say "DEVICE-ACCEPT: FAIL$BAD"; exit "${1:-1}"
}
# waitlog <ERE> <logfile>: poll logcat until the pattern shows (0) or the tries are gone (1).
waitlog() {
  i=0
  while [ "$i" -lt "$tries" ]; do
    ad logcat -d -s OOT3D 2>/dev/null | tr -d '\r' >"$2"
    if grep -aqE "$1" "$2"; then return 0; fi
    i=$((i + 1)); if [ "$POLL" -gt 0 ]; then sleep "$POLL"; fi
  done
  return 1
}

# ---- 1 commit ---
# A hook's GIT_DIR / GIT_INDEX_FILE name another repository: the script clears them and asks the checkout it runs in.
unset GIT_DIR GIT_INDEX_FILE GIT_WORK_TREE GIT_COMMON_DIR GIT_OBJECT_DIRECTORY
head=$(git rev-parse HEAD 2>/dev/null); want=$(git rev-parse --verify -q "$COMMIT^{commit}" 2>/dev/null)
git status --porcelain >"$OUT/commit.log" 2>&1
if [ -z "$want" ] || [ "$head" != "$want" ]; then
  echo "HEAD is ${head:-unknown}, not $COMMIT" >"$OUT/commit.log"; fail commit "HEAD is not $COMMIT" "$OUT/commit.log"; finish 2
elif [ -s "$OUT/commit.log" ]; then
  fail commit "the tree is not clean ($(wc -l <"$OUT/commit.log") paths)" "$OUT/commit.log"; finish 2
fi
pass commit "HEAD $(printf %s "$head" | cut -c1-9), tree clean"

# ---- 2 build --------------------------------------------------------------------------------------
if { if [ -n "${DA_BUILD:-}" ]; then sh -c "$DA_BUILD"; else sh tools/build-guest.sh && sh tests/guest/build.sh build/guest; fi; } >"$OUT/build.log" 2>&1; then
  pass build "guest and guest programs built"
else
  fail build "the build failed" "$OUT/build.log"
  for s in stage suite real app depthcheck; do skip $s "no build"; done; finish
fi

# ---- 3 stage --------------------------------------------------------------------------------------
STAGED=0
stage() {
  st=$TMP/stage
  if [ -n "${DA_STAGE_CMD:-}" ]; then sh -c "$DA_STAGE_CMD \"$st\""; else sh tools/device-suite.sh "$st"; fi || return 1
  ex=$(ad shell "[ -e $D/$RUN ] && echo EXISTS; echo ok" | tr -d '\r')
  case $ex in *EXISTS*) echo "$D/$RUN exists; take a new <run>"; return 1 ;; *ok*) ;; *) echo "adb shell gave no answer"; return 1 ;; esac
  ad shell "mkdir $D/$RUN" || return 1
  ad push "$st/." "$D/$RUN/" || return 1
  hm=$(md5sum <"$st/guest" | cut -d' ' -f1)
  dm=$(ad shell "md5sum $D/$RUN/guest" | tr -d '\r' | cut -d' ' -f1)
  [ "$hm" = "$dm" ] || { echo "guest md5 host $hm device ${dm:-none}"; return 1; }
  echo "pushed to $D/$RUN, guest md5 $hm on both sides"
}
if stage >"$OUT/stage.log" 2>&1; then STAGED=1; pass stage "$(tail -n 1 "$OUT/stage.log")"
else fail stage "$(tail -n 1 "$OUT/stage.log")" "$OUT/stage.log"; fi

# ---- 4 suite --------------------------------------------------------------------------------------
if [ "$STAGED" -ne 1 ]; then skip suite "nothing staged"; else
  t0=$(date +%s)
  adl shell "chmod 755 $D/$RUN/guest && sh $D/$RUN/runall.sh" >"$OUT/suite.log" 2>&1; src=$?
  el=$(($(date +%s) - t0))
  ad shell "cat $D/$RUN/rr.txt" 2>/dev/null | tr -d '\r' >"$OUT/rr.txt"
  v=$(awk -v rc="$src" -v el="$el" '
    /^FAILRUN/ { fr++ }
    /^[TSFC] / { g=$1; n++; split($3, a, /[=\/]/); split($4, b, /[=\/]/)
      if (a[2] == 10 && a[3] == 10 && b[2] == 10 && b[3] == 10) c[g]++; else { bad++; if (!w) w=$2 " " $3 " " $4 } }
    { last=$0 }
    END { if (rc == 124) { print "FAIL timeout after " el " s: rr.txt has " n+0 " program lines" (last == "DONE" ? ", DONE" : ", no DONE"); exit }
          if (last != "DONE") { print "FAIL no DONE after " el " s (adb exit " rc "): rr.txt has " n+0 " program lines"; exit }
          if (fr) { print "FAIL " fr " FAILRUN lines (" el " s)"; exit }
          if (bad) { print "FAIL " bad " of " n " programs not 10/10, first " w " (" el " s)"; exit }
          if (!n) { print "FAIL rr.txt has no program lines (" el " s)"; exit }
          print "PASS t " c["T"]+0 " s " c["S"]+0 " f " c["F"]+0 " c " c["C"]+0 " programs 10/10, seccomp on, DONE (" el " s)" }' "$OUT/rr.txt")
  # what the stage left out: the STAGED line's "not-staged <n>" (b_ and x_ programs), on every verdict
  ns=$(sed -n 's/.* not-staged \([0-9][0-9]*\)$/\1/p' "$OUT/stage.log" | tail -n 1)
  case $v in PASS*) pass suite "${v#PASS }; not staged ${ns:-unknown}" ;; *) fail suite "${v#FAIL }; not staged ${ns:-unknown}" "$OUT/rr.txt" ;; esac
fi

# ---- 5 real ---------------------------------------------------------------------------------------
real() {
  [ "$STAGED" -eq 1 ] || { echo "nothing staged"; return 1; }
  hm=$(md5sum <build/import/code.elf | cut -d' ' -f1)
  dm=$(ad shell "md5sum $D/code.elf" | tr -d '\r' | cut -d' ' -f1)
  [ "$hm" = "$dm" ] || { echo "code.elf md5 host $hm device ${dm:-none}"; return 1; }
  RANGE=${ROMFS_RANGE:-0x2fd800:0x1c00c3f0}
  for k in 1 2 3; do
    t0=$(date +%s)
    adl shell "cd $D/$RUN && ./guest $D/code.elf --romfs $D/oot3d.cci:$RANGE --save-dir $D/$RUN/save-real-$k --frames 60 > real-$k.txt 2>&1"
    [ $? -ne 124 ] || { echo "timeout after $(($(date +%s) - t0)) s: real run $k did not end"; return 1; }
    ad pull "$D/$RUN/real-$k.txt" "$OUT/real-$k.txt" >/dev/null 2>&1 || { echo "no real-$k.txt on the device"; return 1; }
    grep -aq '^guest: net seccomp=on' "$OUT/real-$k.txt" || { echo "run $k lacks guest: net seccomp=on"; return 1; }
  done
  cmp -s "$OUT/real-1.txt" "$OUT/real-2.txt" && cmp -s "$OUT/real-1.txt" "$OUT/real-3.txt" || { echo "the three device logs differ"; return 1; }
  if [ -n "${DA_HOST_CMD:-}" ]; then sh -c "$DA_HOST_CMD" >"$OUT/real-host.txt" 2>&1
  else
    ROM=${DA_ROM:-/home/ben/Projects/3DS Port OoT/Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci}
    sh tools/run-guest.sh "$ROOT/build/import/code.elf" 60 build/guest/guest --romfs "$ROM:$RANGE" --save-dir "$TMP/save-host" --frames 60 >"$OUT/real-host.txt" 2>&1
  fi
  tail -n 13 "$OUT/real-1.txt" | grep -av 'seccomp=' >"$TMP/dev13"
  tail -n 13 "$OUT/real-host.txt" | grep -av 'seccomp=' >"$TMP/host13"
  [ -s "$TMP/host13" ] || { echo "the host run printed nothing"; return 1; }
  cmp -s "$TMP/dev13" "$TMP/host13" || { echo "last 13 lines differ from the host run:"; diff "$TMP/dev13" "$TMP/host13" | head -n 6; return 1; }
  echo "3 logs identical, seccomp=on in each, last 13 lines = host ($(tail -n 1 "$OUT/real-1.txt" | cut -c1-60))"
}
if real >"$OUT/real.log" 2>&1; then pass real "$(tail -n 1 "$OUT/real.log")"; else fail real "$(head -n 1 "$OUT/real.log")" "$OUT/real.log"; fi

# ---- 6 app ----------------------------------------------------------------------------------------
INSTALLED=0
if [ -n "${DA_APP_BUILD:-}" ]; then sh -c "$DA_APP_BUILD \"$OUT/app\""; else sh app/build.sh "$OUT/app"; fi >"$OUT/app-build.log" 2>&1
if ! grep -aq '^APP BUILD: PASS' "$OUT/app-build.log"; then fail app "no APP BUILD: PASS" "$OUT/app-build.log"
elif ! ad install -r "$OUT/app/oot3d.apk" >"$OUT/install.log" 2>&1; then fail app "adb install -r failed" "$OUT/install.log"
else
  INSTALLED=1
  ad shell am force-stop $APP >/dev/null 2>&1; ad logcat -c >/dev/null 2>&1
  ad shell am start -n $APP/.Main --ei frames 60 >"$OUT/app-start.log" 2>&1
  if ! waitlog '(^|[ :])(END|FAIL)( |:|$)' "$OUT/app.log"; then fail app "timeout after ${WAIT} s: no END line" "$OUT/app.log"
  else
    e=$(grep -a 'END ok: frames read [0-9]*, published [0-9]*' "$OUT/app.log" | tail -n 1)
    rd=$(printf '%s' "$e" | sed -n 's/.*frames read \([0-9]*\), published \([0-9]*\).*/\1/p')
    pb=$(printf '%s' "$e" | sed -n 's/.*frames read \([0-9]*\), published \([0-9]*\).*/\2/p')
    if grep -aq 'FAIL' "$OUT/app.log"; then fail app "a FAIL line" "$OUT/app.log"
    elif [ -z "$rd" ] || [ "$rd" != "$pb" ]; then fail app "END is not 'ok, read N, published N' (read ${rd:-?}, published ${pb:-?})" "$OUT/app.log"
    elif ! grep -aq 'timeouts guest 0 app 0' "$OUT/app.log"; then fail app "no 'timeouts guest 0 app 0'" "$OUT/app.log"
    else pass app "END ok: frames read $rd, published $pb, timeouts guest 0 app 0"; fi
  fi
fi

# ---- 7 depthcheck ---------------------------------------------------------------------------------
if [ "$INSTALLED" -ne 1 ]; then skip depthcheck "no installed app"; else
  ad shell am force-stop $APP >/dev/null 2>&1; ad logcat -c >/dev/null 2>&1
  ad shell am start -n $APP/.Main --ei depthcheck 1 >/dev/null 2>&1
  if ! waitlog 'DEPTHCHECK' "$OUT/depth.log"; then fail depthcheck "timeout after ${WAIT} s: no DEPTHCHECK line" "$OUT/depth.log"
  elif grep -a 'DEPTHCHECK conversion' "$OUT/depth.log" | grep -avqE 'DEPTHCHECK conversion 0: 16 of 16 parts exact( \([0-9]+ ms\))?$'; then
    fail depthcheck "$(grep -a 'DEPTHCHECK' "$OUT/depth.log" | tail -n 1 | cut -c1-120)" "$OUT/depth.log"
  elif grep -aqE 'DEPTHCHECK conversion 0: 16 of 16 parts exact( \([0-9]+ ms\))?$' "$OUT/depth.log"; then pass depthcheck "conversion 0: 16 of 16 parts exact"
  else fail depthcheck "$(grep -a 'DEPTHCHECK' "$OUT/depth.log" | tail -n 1 | cut -c1-120)" "$OUT/depth.log"; fi
fi
finish
