#!/bin/sh
# Host check of Main's side of the volume keys (ROADMAP item 142; Java is not run on the host, so
# this reads the source, as check-back.sh does). dispatchKeyEvent must take a volume key before
# the guest's buttons and Android, pass Volume.step the raw action, repeat count and time, and
# step through stepVolume; stepVolume's first adjustStreamVolume call has flags 0 (no panel), and
# a panel (FLAG_SHOW_UI) is asked for only in the branch of Volume.refused.
# Usage: sh tests/app/check-volume-keys.sh   Prints "VOLUME KEYS CHECK: PASS" or the first failing claim.
set -eu
cd "$(dirname "$0")/../.."
M=${MAIN_JAVA:-app/src/dev/oot3dnative/app/Main.java}
fail() { echo "VOLUME KEYS CHECK: FAIL $1"; exit 1; }
cut_body() { awk -v sig="$1" 'index($0, sig) {on=1} on {print} on && /^    }$/ {exit}' "$M"; }
dk=$(cut_body 'public boolean dispatchKeyEvent(KeyEvent e)')
[ -n "$dk" ] || fail "cannot cut dispatchKeyEvent out of Main.java"
echo "$dk" | tr -s ' \n' ' ' | grep -q 'volume.step(e.getKeyCode(), e.getAction(), e.getRepeatCount(), e.getEventTime())' ||
  fail "dispatchKeyEvent does not pass Volume.step the key, raw action, repeat count and event time"
echo "$dk" | grep -q 'if (s != 0) stepVolume(s);' || fail "dispatchKeyEvent does not step through stepVolume"
echo "$dk" | awk '/Volume.isVolumeKey\(e.getKeyCode\(\)\)/ && !v {v=NR} /return true;/ && v && !t {t=NR}
                  /Input.key\(e\)/ {k=NR} END {exit !(v && t && k && v < t && t < k)}' ||
  fail "a volume key is not consumed before Input.key and Android"
sv=$(cut_body 'private void stepVolume(int s)')
[ -n "$sv" ] || fail "cannot cut stepVolume out of Main.java"
# each adjustStreamVolume call, joined onto one line, with what comes before it
calls=$(echo "$sv" | tr '\n' ' ' | tr -s ' ' | grep -o 'adjustStreamVolume([^;]*;')
[ "$(echo "$calls" | grep -c .)" = 2 ] || fail "stepVolume has not exactly two adjustStreamVolume calls"
echo "$calls" | sed -n 1p | grep -q 'AudioManager.ADJUST_LOWER, 0);$' || fail "the step's call has flags other than 0"
echo "$calls" | sed -n 2p | grep -q '(m, AudioManager.ADJUST_RAISE, AudioManager.FLAG_SHOW_UI);$' ||
  fail "the second call is not the refused step's raise with FLAG_SHOW_UI"
echo "$sv" | awk '/Volume.refused\(/ && !r {r=NR} /FLAG_SHOW_UI\);/ {f=NR} END {exit !(r && f && r < f)}' ||
  fail "FLAG_SHOW_UI is asked for outside Volume.refused's branch"
[ "$(grep -c 'adjustStreamVolume(' "$M")" = 2 ] || fail "Main adjusts the volume outside stepVolume"
grep -q 'volumeThread.quitSafely()' "$M" || fail "the volume thread is never ended"
echo "VOLUME KEYS CHECK: PASS"
