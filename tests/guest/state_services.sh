#!/bin/sh
# Savestates of the services (docs/savestate.md): synthetic programs that use gsp::Gpu with VRAM,
# hid:USER with an input script, APT:U, dsp::DSP, fs:USER and y2r:u, saved at a VBlank pair and
# loaded in a new process, must print what the uninterrupted run prints. tests/guest/state.sh
# does the same for the kernel's side; this one runs the programs as tests/guest/run-one.sh
# does (--romfs, a --save-dir made by save_dir, an f_ program's --frames and input script).
#
# For each program and each frame k from 1 (every frame up to 12, then every STEP-th) until a
# run reaches no frame k:
#   uninterrupted run (its own save dir)    -> its lines after "guest: enter"   (the body)
#   --state-save-at k <dir> (its own)       -> the same log plus one "guest: STATE saved" line
#   --state-load <dir> with a fresh, empty --save-dir: the state brings the save files
# The saving run without its STATE line must be the uninterrupted log, and its lines before the
# STATE line followed by the loaded run's lines after "guest: STATE loaded" must be the body.
# A mixer program's --audio-out after the load must be the end of the uninterrupted run's.
# Every program must give at least one split, and the save directory the loaded run leaves must
# hold the files the uninterrupted run's holds, byte for byte.
# Usage: sh tests/guest/state_services.sh [guest-binary] [fixture-dir] [programs...]
#        defaults: build/guest/guest, build/fixtures/guest, the list below
# Prints "STATE-SERVICES: PASS <n> splits" or the differences and "STATE-SERVICES: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
[ $# -ge 2 ] && shift 2 || set --
T=${STATE_DIR:-build/state-services}
STEP=${STEP:-5}
rm -rf "$T"
mkdir -p "$T"
FIX=$T
. tests/guest/save_dir.sh
PROGRAMS=${*:-f_poll_yield f_apt_notify f_apt_home_held f_apt_notify_closed f_hid_input f_hid_accel_script f_hid_cpad f_hid_touch f_hid_five_events f_hid_gyro_event f_hid_gyro_state f_dsp_frame t_dsp_mix_pcm t_dsp_mix_adpcm t_dsp_mix_aux t_dsp_mix_filter t_dsp_mix_filter_edge t_dsp_voice_queue t_dsp_voice_state t_state_services f_input_anchor f_hid_no_input}
fail=0
splits=0
after() { sed -n "/$2/,\$p" "$1" | tail -n +2; }
upto() { sed -n "/$2/q;p" "$1"; }
for p in $PROGRAMS; do
  src=tests/guest/$p.c
  img=$FX/$p.elf
  romfs=$FX/romfs.bin:0x1000:0x1800
  [ "$(sed -n '2p' "$src")" = "// romfs: tree" ] && romfs="$FX/romfs-tree.bin:$(cat "$FX/romfs-tree.range")"
  set -- --romfs "$romfs" --gx-hash 1 --title usa   # as run-one.sh: the USA row
  n=$(sed -n '1s|^// frames: \([0-9][0-9]*\)$|\1|p' "$src")
  [ -n "$n" ] && set -- "$@" --frames "$n"
  [ -e "tests/guest/$p.input" ] && set -- "$@" --input-script "tests/guest/$p.input"
  want=0; [ -n "$n" ] && want=4
  # A mixer program also writes its sound (--audio-out, which changes no line): the loaded run's
  # samples must be the last samples of the uninterrupted run's, as many as it made.
  wav=; case $p in t_dsp_mix_*) wav=1 ;; esac
  sh tools/run-guest.sh "$img" 30 "$G" "$@" --save-dir "$(save_dir "$p.full" "$src")" ${wav:+--audio-out "$T/$p.full.wav"} >"$T/$p.full" 2>&1
  rc=$?
  if [ "$rc" -ne "$want" ] || ! grep -aq '^debug: PASS' "$T/$p.full"; then
    echo "FAIL: $p uninterrupted (exit $rc)"; grep -av '^svc ' "$T/$p.full" | tail -n 3; fail=1; continue
  fi
  after "$T/$p.full" '^guest: enter ' >"$T/$p.body"
  k=1
  mine=0
  while :; do
    st=$T/$p.$k.state
    sh tools/run-guest.sh "$img" 30 "$G" "$@" --save-dir "$(save_dir "$p.$k.s" "$src")" --state-save-at "$k" "$st" >"$T/$p.$k.save" 2>&1
    rc=$?
    if ! grep -aq '^guest: STATE' "$T/$p.$k.save"; then
      break   # the program ended before frame k
    fi
    grep -av '^guest: STATE saved at frame ' "$T/$p.$k.save" >"$T/$p.$k.rest"
    if [ "$rc" -ne "$want" ] || ! grep -aq "^guest: STATE saved at frame $k " "$T/$p.$k.save" ||
       ! cmp -s "$T/$p.full" "$T/$p.$k.rest"; then
      echo "FAIL: $p save at frame $k (exit $rc) changed the run or wrote no state"
      grep -a '^guest: STATE\|^guest: STOP' "$T/$p.$k.save"; diff "$T/$p.full" "$T/$p.$k.rest" | head -n 5
      fail=1; break
    fi
    mkdir -p "$T/$p.$k.l"
    sh tools/run-guest.sh "$img" 30 "$G" "$@" --save-dir "$T/$p.$k.l" ${wav:+--audio-out "$T/$p.$k.wav"} --state-load "$st" >"$T/$p.$k.load" 2>&1
    rc=$?
    sound=ok
    if [ -n "$wav" ] && ! python3 -c "
import sys
a=open(sys.argv[1],'rb').read()[44:]; b=open(sys.argv[2],'rb').read()[44:]
sys.exit(0 if 0 < len(b) <= len(a) and a[len(a)-len(b):] == b else 1)" "$T/$p.full.wav" "$T/$p.$k.wav" 2>/dev/null; then
      sound=differs
    fi
    { after "$T/$p.$k.save" '^guest: enter ' | upto - '^guest: STATE saved'; after "$T/$p.$k.load" '^guest: STATE loaded'; } >"$T/$p.$k.split"
    if [ "$rc" -ne "$want" ] || ! cmp -s "$T/$p.body" "$T/$p.$k.split"; then
      echo "FAIL: $p split at frame $k (load exit $rc):"
      diff "$T/$p.body" "$T/$p.$k.split" | head -n 10
      grep -a '^guest: STOP\|^guest: FAIL' "$T/$p.$k.load"
      fail=1
    elif [ "$sound" != ok ]; then
      echo "FAIL: $p split at frame $k: the loaded run's sound is not the end of the uninterrupted run's"
      fail=1
    elif ! diff -r "$T/save/$p.full" "$T/$p.$k.l" >/dev/null 2>&1 &&
         ! { [ ! -d "$T/save/$p.full/savedata" ] && [ -z "$(ls -A "$T/$p.$k.l")" ]; }; then
      echo "FAIL: $p split at frame $k: the loaded run's save directory differs"
      diff -r "$T/save/$p.full" "$T/$p.$k.l" | head -n 5
      fail=1
    else
      splits=$((splits + 1)); mine=$((mine + 1))
    fi
    if [ "$k" -lt 12 ]; then k=$((k + 1)); else k=$((k + STEP)); fi
  done
  [ "$mine" -gt 0 ] || { echo "FAIL: $p gave no split (first save: $(grep -a '^guest: STATE' "$T/$p.1.save"))"; fail=1; }
  # A state of format 3 (HID's record cut to its first 88 bytes, before the gyroscope's fields)
  # loads with the gyroscope enabled, nothing written to the ring yet and nothing carried
  # (runtime/hle/state.cpp): it runs on as the same state of format 4 with those fields set so
  # (gyro_on 1 at byte 88, the rest of the record 0), and the ring moves after the load.
  if [ "$p" = f_hid_gyro_state ] && [ -f "$T/$p.5.state/guest.bin" ]; then
    for v in 3 4; do rm -rf "$T/$p.v$v.state"; cp -r "$T/$p.5.state" "$T/$p.v$v.state"; done
    python3 -c "
import struct,sys
d=open(sys.argv[1],'rb').read()
def conv(version):
    out=bytearray(d[:24]); out[8]=version; at=24
    while at < len(d):
        t,n=struct.unpack_from('<II',d,at)
        body=d[at+8:at+8+n]
        if t == 12: body=body[:88] if version == 3 else body[:88]+struct.pack('<I',1)+bytes(n-92)
        out+=struct.pack('<II',t,len(body))+body; at+=8+n
    return out
for v in (3, 4): open(sys.argv[2]+'.v%d.state/guest.bin'%v,'wb').write(conv(v))" "$T/$p.5.state/guest.bin" "$T/$p"
    for v in 3 4; do
      mkdir -p "$T/$p.v$v.l"
      sh tools/run-guest.sh "$img" 30 "$G" "$@" --save-dir "$T/$p.v$v.l" --state-load "$T/$p.v$v.state" >"$T/$p.v$v.load" 2>&1
      after "$T/$p.v$v.load" '^guest: STATE loaded' | grep -a '^debug: ' >"$T/$p.v$v.lines"
    done
    moved=$(grep -a '^debug: gyro ' "$T/$p.v3.lines" | cut -d' ' -f3 | sort -u | wc -l)
    if [ -s "$T/$p.v3.lines" ] && cmp -s "$T/$p.v3.lines" "$T/$p.v4.lines" && [ "$moved" -gt 1 ]; then
      splits=$((splits + 1))
    else
      echo "FAIL: $p: a format 3 state did not load with the gyroscope enabled and nothing carried ($moved ring indexes after the load)"
      diff "$T/$p.v4.lines" "$T/$p.v3.lines" | head -n 5
      fail=1
    fi
  fi
done
if [ "$fail" -eq 0 ]; then echo "STATE-SERVICES: PASS $splits splits"; else echo "STATE-SERVICES: FAIL"; exit 1; fi
