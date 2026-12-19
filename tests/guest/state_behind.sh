#!/bin/sh
# A save written behind the game (docs/savestate.md, "Behind the game"; --state-part-fd, as the app
# and pica-live --part give it): the guest copies the state at the pair, goes on, and a thread of it
# writes the files. Under pica-live, with f_boundary_draw:
#   whole   the save answers, names its copy, and the state loads to the pictures of the saving run
#   end     a run that ends, or is asked to stop, while the thread writes (strace holds every fsync
#           for 0.1 s) finishes the save and answers it before it ends
#   order   what a power loss sees, over an older state, with RENAME_EXCHANGE and without (Android's
#           shared storage, exFAT): every file of <dir>.tmp and <dir>.tmp itself fsynced after their
#           last change and before the first rename, the parent after the last rename, and the older
#           state's files removed only after that
#   kill    SIGKILL at every mkdirat, rename, fsync and unlinkat of that thread, over an older state
#           and over none: <dir> then loads, as the older state or as the new one whole; without an
#           older one it is absent or whole
# Usage: sh tests/guest/state_behind.sh [guest-binary] [fixture-dir] [build-dir]
# Prints "STATE-BEHIND: PASS <n> checks, <k> kills", "skip  <why>" lines (no strace: whole only) or
# what failed and "STATE-BEHIND: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
B=${3:-build}
T=${STATE_DIR:-build/state-behind}
rm -rf "$T"
mkdir -p "$T"
T=$(cd "$T" && pwd)
IMG=$FX/f_boundary_draw.elf
ROMFS=$FX/romfs.bin:0x1000:0x1800
fail=0 checks=0 kills=0
ok() { checks=$((checks + 1)); }
bad() { echo "FAIL: $*"; fail=1; }
TRACE=mkdirat,openat,write,fsync,/rename,unlinkat
live() {  # live <tag> "<pica-live options>" "<strace options>" <frames>: the log in $T/<tag>.txt
  mkdir -p "$T/$1.sd"
  # A save's files come with the state; a load wants an empty save directory.
  case $2 in
  *" load "*) ;;
  *) mkdir "$T/$1.sd/savedata" && printf 'kept\n' >"$T/$1.sd/savedata/a.bin" ;;
  esac
  st=
  [ -z "$3" ] || st="strace -f -q -s 0 -o $T/$1.tr $3"
  # shellcheck disable=SC2086
  timeout -s KILL 120 "$B/pica-live" "$T/$1.bin" "$T/$1" 2000 --digest --part $2 -- $st \
    sh tools/run-guest.sh "$IMG" 60 "$G" --romfs "$ROMFS" --save-dir "$T/$1.sd" --boundary "$T/$1.bin" \
    --frames "$4" >"$T/$1.txt" 2>&1
}
saved_at() { sed -n 's/^guest: STATE saved at frame \([0-9]*\) .*/\1/p' "$1"; }
frame_of() { sed -n 's/^frame \([0-9]*\)$/\1/p' "$1/meta.txt" 2>/dev/null; }

# --- whole ---------------------------------------------------------------------------------------
live a "--request 1 save $T/s" "" 12
f=$(saved_at "$T/a.txt")
if [ -n "$f" ] && grep -aq "^guest: STATE copied at frame $f in [0-9]* ms, written behind the game" "$T/a.txt" &&
   grep -qx 'pica-live: state request answered 1' "$T/a.txt" && grep -qx 'pica-live: command exit 4' "$T/a.txt" &&
   [ ! -e "$T/s.tmp" ] && [ "$(cat "$T/s/savedata/a.bin")" = kept ] && [ ! -e "$T/s/picture.ppm" ]; then
  ok
else
  bad "whole: no save behind the game: $(grep -a '^pica-live\|STATE' "$T/a.txt" | tail -n 4 | tr '\n' ' ')"
  echo "STATE-BEHIND: FAIL"; exit 1
fi
# The load restarts the guest from the state: its pictures from frame f on are the saving run's.
live b "--request $((f + 1)) load $T/s" "" 12
awk -v n="$f" '$2 >= n' "$T/a/digests.txt" >"$T/a.pic"
sed -n "/^frame $f /,\$p" "$T/b/digests.txt" | tail -n "$(wc -l <"$T/a.pic")" >"$T/b.pic"
grep -qx "pica-live: restarted from $T/s at frame $f" "$T/b.txt" && [ -s "$T/a.pic" ] &&
  cmp -s "$T/a.pic" "$T/b.pic" && ok || bad "whole: the state does not load to the saving run's pictures"

loads() {  # loads <dir>: the guest starts from it
  rm -rf "$T/ld.sd"
  sh tools/run-guest.sh "$IMG" 30 "$G" --romfs "$ROMFS" --save-dir "$T/ld.sd" --frames 13 --state-load "$1" >"$T/ld.txt" 2>&1
  grep -aq '^guest: STATE loaded from ' "$T/ld.txt"
}

if ! command -v strace >/dev/null 2>&1; then
  echo "skip  a save behind the game: its end, order and kills: no strace on this runner"
else
  # --- end ---------------------------------------------------------------------------------------
  SLOW="-e trace=fsync -e inject=fsync:delay_enter=100000"
  live e1 "--request 1 save $T/e1.s" "$SLOW" 7
  grep -qx 'pica-live: command exit 4' "$T/e1.txt" && [ -n "$(saved_at "$T/e1.txt")" ] && loads "$T/e1.s" && ok ||
    bad "end: the run ended without its save: $(grep -a '^pica-live\|STATE' "$T/e1.txt" | tail -n 4 | tr '\n' ' ')"
  live e2 "--request 1 save $T/e2.s --stop-after 8" "$SLOW" 100000
  grep -qx 'pica-live: command exit 5' "$T/e2.txt" && [ -n "$(saved_at "$T/e2.txt")" ] && loads "$T/e2.s" && ok ||
    bad "end: the run was stopped without its save: $(grep -a '^pica-live\|STATE' "$T/e2.txt" | tail -n 4 | tr '\n' ' ')"

  # --- order -------------------------------------------------------------------------------------
  for way in exchange aside; do
    [ $way = aside ] && export OOT3D_STATE_NO_EXCHANGE=1
    cp -R "$T/s" "$T/o.$way.s"
    live "o.$way" "--request 1 save $T/o.$way.s" "-e trace=$TRACE" 12
    r=$(python3 - "$T/o.$way.tr" "$T/o.$way.s" <<'EOF'
import os, re, sys
trace, d = sys.argv[1], sys.argv[2]
tmp, parent = d + ".tmp", os.path.dirname(d)
events, pending = [], {}
for line in open(trace, errors="replace"):
    m = re.match(r"^(\d+) +(.*)$", line.rstrip("\n"))
    if not m:
        continue
    tid, rest = m.group(1), m.group(2)
    r = re.match(r"^<\.\.\. (\w+) resumed>(.*)$", rest)
    if r:
        if tid in pending:
            pending.pop(tid)["text"] += r.group(2)
        continue
    c = re.match(r"^(\w+)\((.*)$", rest)
    if not c:
        continue
    e = {"tid": tid, "call": c.group(1), "text": c.group(2)}
    events.append(e)
    if rest.endswith("<unfinished ...>"):
        e["text"] = e["text"][:-len("<unfinished ...>")]
        pending[tid] = e
def die(why):
    print("FAIL " + why)
    sys.exit(0)
fds, out = {}, []
for e in events:
    ret = re.search(r"\) += (-?\d+)", e["text"])
    if ret is None or int(ret.group(1)) < 0:
        continue
    paths = re.findall(r'"((?:[^"\\]|\\.)*)"', e["text"])
    if e["call"] == "openat":
        fds[int(ret.group(1))] = paths[0]
        if "O_CREAT" not in e["text"]:
            continue
        e["path"] = paths[0]
    elif e["call"] in ("write", "fsync"):
        e["path"] = fds.get(int(re.match(r"\s*(\d+)", e["text"]).group(1)))
    else:
        e["path"] = paths[0] if paths else None
    out.append(e)
made = [i for i, e in enumerate(out) if e["call"] == "mkdirat" and e["path"] == tmp]
if len(made) != 1:
    die("not one mkdirat of <dir>.tmp")
own = out[made[0]]["tid"]
ev = [e for e in out[made[0]:] if e["tid"] == own]
ren = [i for i, e in enumerate(ev) if e["call"].startswith("rename")]
if not ren:
    die("no rename")
last = {}
for i, e in enumerate(ev[:ren[0]]):
    p = e["path"] or ""
    if e["call"] in ("write", "openat") and p.startswith(tmp + "/"):
        last[p] = i
    if e["call"] in ("openat", "mkdirat") and p.startswith(tmp + "/"):
        last[os.path.dirname(p)] = i
for want in ("guest.bin", "renderer.bin", "meta.txt", "savedata/a.bin", "savedata", "OOT3DSST"):
    if tmp + "/" + want not in last:
        die("%s is not written" % want)
for p, i in last.items():
    if not any(e["call"] == "fsync" and e["path"] == p for e in ev[i + 1:ren[0]]):
        die("%s not fsynced before the rename" % p)
sync = [i for i, e in enumerate(ev) if i > ren[-1] and e["call"] == "fsync" and e["path"] == parent]
if not sync:
    die("the parent not fsynced after the rename")
gone = [i for i, e in enumerate(ev) if i > ren[0] and e["call"] == "unlinkat"]
if not gone or gone[0] < sync[0]:
    die("the older state removed before the rename is on the disk")
print("ok")
EOF
)
    [ "$r" = ok ] && [ -n "$(saved_at "$T/o.$way.txt")" ] && ok || bad "order, $way: $r"
    unset OOT3D_STATE_NO_EXCHANGE
  done

  # --- kill --------------------------------------------------------------------------------------
  old=$(frame_of "$T/s")
  for way in exchange aside none; do
    [ $way = none ] && tr=o.exchange || tr=o.$way
    own=$(grep -a "mkdirat(.*/$tr\.s\.tmp\"" "$T/$tr.tr" | head -n 1 | awk '{print $1}')
    for call in mkdirat fsync /rename unlinkat; do
      n=$(grep -a "^$own  *[a-z0-9]*(" "$T/$tr.tr" | awk '{print $2}' | grep -c "^$(echo $call | sed 's|^/||')")
      k=1
      while [ "$k" -le "$n" ]; do
        # Kills at the calls of the thread that writes: no other thread of the guest makes k of them.
        rm -rf "$T/k.s" "$T/k.s.tmp" "$T/k.s.old" "$T/k.sd"
        [ $way = none ] || cp -R "$T/s" "$T/k.s"
        [ $way = aside ] && export OOT3D_STATE_NO_EXCHANGE=1
        live k "--request 4 save $T/k.s" "-e trace=$call -e inject=$call:signal=SIGKILL:when=$k" 14
        unset OOT3D_STATE_NO_EXCHANGE
        if grep -aq 'killed by SIGKILL' "$T/k.tr"; then
          kills=$((kills + 1))
          if loads "$T/k.s"; then
            now=$(frame_of "$T/k.s")
            [ -s "$T/k.s/renderer.bin" ] && [ "$(cat "$T/k.s/savedata/a.bin")" = kept ] && [ -n "$now" ] ||
              bad "kill, $way, $call #$k: the state at frame $now is not whole"
          elif [ $way != none ] || [ -e "$T/k.s" ]; then
            bad "kill, $way, $call #$k: the state does not load: $(ls -d "$T"/k.s* | tr '\n' ' ') $(tail -n 1 "$T/ld.txt")"
          fi
        elif [ $way != none ]; then
          bad "kill, $way, $call #$k: no kill"
        fi
        k=$((k + 1))
      done
    done
  done
  [ -n "$old" ] && [ "$kills" -ge 30 ] && ok || bad "kill: only $kills kills"
fi
if [ "$fail" -eq 0 ]; then echo "STATE-BEHIND: PASS $checks checks, $kills kills"; else echo "STATE-BEHIND: FAIL"; fi
exit "$fail"
