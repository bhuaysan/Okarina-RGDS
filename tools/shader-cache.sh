#!/bin/sh
# The shader cache of a game on the RG DS, for the builder's --shader-cache (docs/builder.md, "The
# shader cache in the APK"): the first start of a build that carries it copies the programs instead
# of building them, and has the pairs that play made there. Only reads on the device.
#
# Usage: sh tools/shader-cache.sh pull [--package <name>] [<dir>]
#   <name>  the app whose cache is taken (default dev.okarina.game; dev.okarina.app is the
#           developer build's). It must have finished a first start (shader-cache/list.stamp).
#   <dir>   where the files go (default build/shader-cache); it is replaced when it holds an
#           earlier pull, and refused when it holds anything else.
# The app's private folder needs a root shell (the RG DS's adb shell is one) or a debuggable app.
# The files come from the game's shaders: keep them out of git, as everything in build/.
#
# Last line: "SHADER CACHE: PULLED <n> programs to <dir>" (exit 0) or "SHADER CACHE: ERROR <what>"
# (exit 2). Environment: ADB (the adb binary), SERIAL (adb -s).
set -eu
cd "$(dirname "$0")/.."
err() { echo "SHADER CACHE: ERROR $*"; exit 2; }
usage() { err "usage: sh tools/shader-cache.sh pull [--package <name>] [<dir>]"; }
ADB=${ADB:-$HOME/Tools/android-sdk/platform-tools/adb}
adb() { "$ADB" ${SERIAL:+-s "$SERIAL"} "$@" </dev/null; }

[ "${1:-}" = pull ] || usage
shift
PKG=dev.okarina.game
if [ "${1:-}" = --package ]; then PKG=${2:-}; shift 2 || usage; fi
case $PKG in ''|*[!A-Za-z0-9._]*) err "\"$PKG\" is no package name" ;; esac
case ${1:-} in -*) usage ;; esac
OUT=${1:-build/shader-cache}
OUT=${OUT%/}
[ $# -le 1 ] || usage
if [ -e "$OUT" ]; then
  [ -d "$OUT" ] || err "$OUT is not a folder"
  other=$(find "$OUT" -mindepth 1 ! -name '*.bin' ! -name list.stamp | head -n 1)
  [ -z "$other" ] || err "$OUT holds something else ($other): give another folder"
fi

DIR=/data/data/$PKG/files/shader-cache
[ "$(adb get-state 2>/dev/null || true)" = device ] || err "no device over adb"
AS=
[ "$(adb shell id -u | tr -d '\r')" = 0 ] || AS="run-as $PKG "
stamp=$(adb shell "${AS}cat $DIR/list.stamp 2>/dev/null" | tr -d '\r' || true)
case $stamp in
  "shader-list "*) ;;
  *) err "$PKG has no finished shader cache: start the game once and let it build its shaders" ;;
esac

TMP=$OUT.part
rm -rf "$TMP"
mkdir -p "$TMP"
trap 'rm -rf "$TMP"' EXIT
# The names are 16 hex digits and .bin (fshader.cpp): nothing for a shell to split.
adb exec-out "${AS}sh -c 'cd $DIR && tar cf - list.stamp *.bin 2>/dev/null'" >"$TMP/cache.tar"
tar xf "$TMP/cache.tar" -C "$TMP" || err "the copy from the device is cut short"
rm "$TMP/cache.tar"
n=$(find "$TMP" -name '*.bin' | wc -l)
want=$(printf '%s\n' "$stamp" | sed -n 's/^programs //p')
[ "$n" -ge "${want:-1}" ] || err "only $n of the ${want:-?} programs came from the device"
rm -rf "$OUT"
mv "$TMP" "$OUT"
printf '%s\n' "$stamp" | sed -n 's/^GL_/  GL_/p'
echo "SHADER CACHE: PULLED $n programs to $OUT"
