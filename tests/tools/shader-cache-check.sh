#!/bin/sh
# tools/shader-cache.sh against a fake adb, whose device is a folder: a pull with a root shell and
# over run-as, a second pull that replaces the first, and the refusals, which leave what was there.
# Usage: sh tests/tools/shader-cache-check.sh <scratch dir>  (last line: SHADER CACHE CHECK: PASS)
set -u
W=$1
cd "$(dirname "$0")/../.." || exit 1
rm -rf "$W"; mkdir -p "$W"
FAKE=$(cd "$W" && pwd)/fake; export FAKE
bad=0
cat >"$W/adb" <<'EOF'
#!/bin/sh
# fake adb: /data/data is $FAKE/data; run-as is only logged.
cmd=$1; shift
case $cmd in
  get-state) cat "$FAKE/state" ;;
  shell|exec-out)
    echo "$*" >>"$FAKE/calls"
    [ "$*" = "id -u" ] && { cat "$FAKE/uid"; exit 0; }
    sh -c "$(echo "$*" | sed -e "s|/data/data|$FAKE/data|g" -e 's|^run-as [^ ]* ||')" ;;
esac
EOF
chmod +x "$W/adb"
ADB=$(cd "$W" && pwd)/adb; export ADB
C=$FAKE/data/dev.okarina.game/files/shader-cache
mkdir -p "$C"
echo device >"$FAKE/state"; echo 0 >"$FAKE/uid"
for i in 1 2 3; do echo "binary $i" >"$C/000000000000000$i.bin"; done
echo key >"$C/vertex.keys"
stamp() { printf 'shader-list 2\nversionCode 1\nGL_RENDERER R\nGL_VERSION V\nprograms %s\n' "$1" >"$C/list.stamp"; }
stamp 3
run() { # run <label> <exit> <text in the output> <args...>
  l=$1; x=$2; t=$3; shift 3
  out=$(sh tools/shader-cache.sh "$@" 2>&1); got=$?
  case $out in *"$t"*) [ "$got" = "$x" ] && { echo "ok:   $l"; return; } ;; esac
  echo "FAIL: $l: exit $got, $out"; bad=1
}
O=$W/out
run "a pull takes every program" 0 "PULLED 3 programs to $O" pull "$O"
[ "$(cat "$O/0000000000000002.bin")" = "binary 2" ] && [ -f "$O/list.stamp" ] && [ ! -e "$O/vertex.keys" ] ||
  { echo "FAIL: the pulled files differ"; bad=1; }
grep -q run-as "$FAKE/calls" && { echo "FAIL: run-as with a root shell"; bad=1; }
rm "$C/0000000000000001.bin"; echo 2000 >"$FAKE/uid"; stamp 2
run "a second pull over run-as replaces the first" 0 "PULLED 2 programs" pull "$O"
[ ! -e "$O/0000000000000001.bin" ] && grep -q "run-as dev.okarina.game " "$FAKE/calls" ||
  { echo "FAIL: the earlier pull is still there, or no run-as"; bad=1; }
stamp 5
run "fewer programs than the stamp says is an error" 2 "only 2 of the 5" pull "$O"
rm "$C/list.stamp"
run "a cache without a stamp is refused" 2 "no finished shader cache" pull "$O"
run "another package is asked for" 2 "dev.okarina.app has no finished" pull --package dev.okarina.app "$O"
run "a package name with a shell's letters is refused" 2 "no package name" pull --package 'a;b' "$O"
echo offline >"$FAKE/state"
run "no device" 2 "no device over adb" pull "$O"
mkdir "$W/mine"; echo x >"$W/mine/notes.txt"
run "a folder with other files is refused" 2 "holds something else" pull "$W/mine"
[ -f "$W/mine/notes.txt" ] && [ -f "$O/0000000000000002.bin" ] && [ ! -e "$O.part" ] ||
  { echo "FAIL: a refusal changed a folder"; bad=1; }
run "no command is a usage error" 2 "usage" 
[ "$bad" -eq 0 ] || { echo "SHADER CACHE CHECK: FAIL"; exit 1; }
echo "SHADER CACHE CHECK: PASS"
