#!/bin/sh
# The save's power-loss order (runtime/hle/ipc_fs.cpp, the commit: steps 1-3), which no kill test
# sees - a SIGKILL leaves the page cache, so a missing fsync passes tools/save-kill.sh and
# tests/guest/save_kill_syscalls.sh. Here strace records every host call that opens, changes or
# syncs the save directory while t_fs_save_kill and t_fs_save_kill_first run (no kill), and the
# trace must show, for every job of the save's helper thread:
#   - each undo file fsynced, then savedata.undo.tmp fsynced, then renamed to savedata.undo, then
#     --save-dir fsynced - all before the first in-place change (ftruncate, pwrite64, unlinkat) of
#     a file in savedata/;
#   - each file of savedata/ the job changed fsynced after its last change, then savedata/
#     fsynced, all before the commit point (savedata.undo renamed to savedata.drop), and --save-dir
#     fsynced after that rename;
# and of the guest threads: none changes a file in savedata/ (their changes go to savedata.work,
# the view), and none changes the view while a helper job runs (the first change after a commit
# waits for it, so at most one commit is ever not yet durable).
# Usage: sh tests/guest/save_order.sh [guest-binary] [fixture-dir]
# Prints "SAVE-ORDER: PASS <n> jobs", "skip  <why>" (no strace) or what failed and
# "SAVE-ORDER: FAIL".
set -u
cd "$(dirname "$0")/../.."
G=${1:-build/guest/guest}
FX=${2:-build/fixtures/guest}
T=${STATE_DIR:-build/save-order}
command -v strace >/dev/null 2>&1 || { echo "skip  the save's power-loss order: no strace on this runner"; exit 0; }
rm -rf "$T" && mkdir -p "$T"
fail() { echo "FAIL: $*"; echo "SAVE-ORDER: FAIL"; exit 1; }
jobs=0
for prog in t_fs_save_kill:"kill 270" t_fs_save_kill_first:"kill first"; do
  name=${prog%%:*} seed=${prog#*:}
  sd="$T/$name"
  mkdir -p "$sd/savedata" && printf '%s\n' "$seed" >"$sd/savedata/read.bin"
  strace -f -q -s 0 -o "$T/$name.tr" -e trace=openat,dup2,dup3,mkdirat,renameat2,unlinkat,ftruncate,pwrite64,write,fsync \
    sh tools/run-guest.sh "$FX/$name.elf" 30 "$G" --save-dir "$sd" >"$T/$name.log" 2>&1
  grep -aqx "debug: PASS ${name#t_}" "$T/$name.log" || fail "$name does not pass under strace: $(tail -n 1 "$T/$name.log")"
  n=$(python3 - "$T/$name.tr" "$sd" <<'EOF'
import re, sys
trace, sd = sys.argv[1], sys.argv[2]
sav, work = sd + "/savedata", sd + "/savedata.work"
tmp, undo, drop = sd + "/savedata.undo.tmp", sd + "/savedata.undo", sd + "/savedata.drop"
def die(why):
    print("FAIL " + why)
    sys.exit(0)
# One event per call, at its entry (an "<unfinished ...>" line), completed by its "resumed" line.
events, pending = [], {}
for line in open(trace, errors="replace"):
    m = re.match(r"^(\d+) (.*)$", line.rstrip("\n"))
    if not m:
        continue
    tid, rest = int(m.group(1)), m.group(2)
    r = re.match(r"^<\.\.\. (\w+) resumed>(.*)$", rest)
    if r:
        e = pending.pop(tid, None)
        if e is not None:
            e["text"] += r.group(2)
        continue
    c = re.match(r"^(\w+)\((.*)$", rest)
    if not c:
        continue
    e = {"tid": tid, "call": c.group(1), "text": c.group(2)}
    events.append(e)
    if rest.endswith("<unfinished ...>"):
        e["text"] = e["text"][: -len("<unfinished ...>")]
        pending[tid] = e
fds, out = {}, []
for e in events:
    t = e["text"]
    ret = re.search(r"\) += (-?\d+)", t)
    ok = ret is not None and int(ret.group(1)) >= 0
    paths = re.findall(r'"((?:[^"\\]|\\.)*)"', t)
    if e["call"] == "openat":
        if ok:
            fds[int(ret.group(1))] = paths[0]
        continue
    if e["call"] in ("dup2", "dup3"):   # the view's reopen at the same descriptor
        if ok:
            fds[int(ret.group(1))] = fds.get(int(re.match(r"\s*(\d+)", t).group(1)))
        continue
    if not ok:
        continue
    if e["call"] in ("ftruncate", "pwrite64", "write", "fsync"):
        fd = int(re.match(r"\s*(\d+)", t).group(1))
        if fd <= 2:
            continue
        e["path"] = fds.get(fd)
    else:
        e["path"] = paths[0] if paths else None
        e["to"] = paths[1] if len(paths) > 1 else None
    out.append(e)
events = out
def under(p, d):
    return p is not None and p.startswith(d + "/")
starts = [i for i, e in enumerate(events) if e["call"] == "mkdirat" and e["path"] == tmp]
if not starts:
    die("no helper job (no mkdirat of savedata.undo.tmp)")
helper = events[starts[0]]["tid"]
change = ("ftruncate", "pwrite64", "unlinkat", "renameat2", "mkdirat", "write")
for i, e in enumerate(events):
    if e["tid"] != helper and e["call"] in change and (under(e["path"], sav) or e["call"] != "mkdirat" and e["path"] == sav):
        die("guest thread %d: %s on %s, a file of savedata/ (event %d)" % (e["tid"], e["call"], e["path"], i))
bounds = starts + [len(events)]
for j in range(len(starts)):
    hev = [(i, events[i]) for i in range(bounds[j], bounds[j + 1]) if events[i]["tid"] == helper]
    first, last = hev[0][0], hev[-1][0]
    for i in range(first, last + 1):
        e = events[i]
        if e["tid"] != helper and e["call"] in change and (under(e["path"], work) or e["path"] == work):
            die("job %d: guest thread %s on %s while the helper's job ran (event %d)" % (j + 1, e["call"], e["path"], i))
    def at(pred, after=-1):
        for i, e in hev:
            if i > after and pred(e):
                return i
        return None
    r1 = at(lambda e: e["call"] == "renameat2" and e["path"] == tmp and e["to"] == undo)
    r2 = at(lambda e: e["call"] == "renameat2" and e["path"] == undo and e["to"] == drop)
    if r1 is None or r2 is None:
        die("job %d: no rename of savedata.undo.tmp or of savedata.undo" % (j + 1))
    written = {}
    for i, e in hev:
        if i < r1 and e["call"] == "write" and under(e["path"], tmp):
            written[e["path"]] = i
    for p, w in written.items():
        s = at(lambda e, p=p: e["call"] == "fsync" and e["path"] == p, w)
        if s is None or s > r1:
            die("job %d: undo file %s not fsynced before savedata.undo.tmp is renamed" % (j + 1, p))
    if not written:
        die("job %d: no undo file written" % (j + 1))
    d1 = at(lambda e: e["call"] == "fsync" and e["path"] == tmp, max(written.values()))
    if d1 is None or d1 > r1:
        die("job %d: savedata.undo.tmp not fsynced after its files and before its rename" % (j + 1))
    inplace = [i for i, e in hev if e["call"] in ("ftruncate", "pwrite64", "unlinkat", "write") and under(e["path"], sav)]
    if not inplace:
        die("job %d: no in-place change of savedata/" % (j + 1))
    s1 = at(lambda e: e["call"] == "fsync" and e["path"] == sd, r1)
    if s1 is None or s1 > inplace[0]:
        die("job %d: --save-dir not fsynced after the undo's rename and before the first in-place change" % (j + 1))
    if inplace[-1] > r2:
        die("job %d: savedata/ changed after the commit point" % (j + 1))
    lastw = {}
    for i, e in hev:
        if i in inplace and e["call"] != "unlinkat":
            lastw[e["path"]] = i
    for p, w in lastw.items():
        s = at(lambda e, p=p: e["call"] == "fsync" and e["path"] == p, w)
        if s is None or s > r2:
            die("job %d: %s not fsynced before the commit point" % (j + 1, p))
    d2 = at(lambda e: e["call"] == "fsync" and e["path"] == sav, inplace[-1])
    if d2 is None or d2 > r2:
        die("job %d: savedata/ not fsynced after its last change and before the commit point" % (j + 1))
    s2 = at(lambda e: e["call"] == "fsync" and e["path"] == sd, r2)
    if s2 is None:
        die("job %d: --save-dir not fsynced after the commit point" % (j + 1))
print(len(starts))
EOF
)
  case $n in
    [0-9]*) jobs=$((jobs + n)) ;;
    *) fail "$name: ${n#FAIL }" ;;
  esac
done
[ $jobs -ge 4 ] || fail "only $jobs helper jobs"
echo "SAVE-ORDER: PASS $jobs jobs: undo durable before savedata/ changes, savedata/ durable before the commit point, no guest change of savedata/ or of the view during a job"
