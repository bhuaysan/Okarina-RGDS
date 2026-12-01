#!/usr/bin/env python3
"""Round 160 (ROADMAP item 116, slice 1): tools/device-profile.sh and tools/device-profile.py.

Usage: python3 tests/tools/device-profile-check.py <scratch dir>
Prints "DEVICE PROFILE CHECK: PASS <n> cases" last, or FAIL lines and exits 1.

The cases (all synthetic; no device, no ROM):
  syms          a hand-made ELF32 with two FUNC symbols (one Thumb, bit 0 set), an OBJECT and a
                NOTYPE: two lines, sorted, the Thumb address even
  summary       samples of every bucket - game (two functions, the nearest symbol below the PC),
                the patch stubs, libguest.so, kernel, [vdso], a PC in no mapping - and two
                samples of another pid: the exact shares, the unmapped count, the top list, the
                stat counters per VBlank and the last line
  missing-*     each input of the summary removed or broken in turn: the last line is
                `profile: ERROR ...`, exit 1, no `profile: <scene> game` line
  watch-skip    the device watcher (the heredoc in device-profile.sh, run on the host with a fake
                logcat and a fake simpleperf): with skip 1 it attaches to the second run's pid,
                starts at that run's window line and stops both simpleperfs with SIGINT at its
                MEASURE line; with skip 0 the first pid
  watch-early   the run ends (END ok) before a window line: no simpleperf started, `end the run
                ended before its window`, exit 1
  flow-ok       device-profile.sh with a fake adb, a stub measure and a stub extract: the summary
                is printed and its last line is the profile line, exit 0; --out is passed on
  flow-*        the same with one failure each - no root, the watcher saw no window, the measure
                run failed, no perf.data pulled: `profile: ERROR ...` last, exit 1
"""
import os
import shutil
import stat
import struct
import subprocess
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
TOOL_PY = os.path.join(ROOT, "tools", "device-profile.py")
TOOL_SH = os.path.join(ROOT, "tools", "device-profile.sh")
W = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else "/tmp/device-profile-check"
fails = []
cases = 0


def check(name, ok, detail=""):
    global cases
    cases += 1
    if not ok:
        fails.append(f"FAIL: {name}: {detail}")


def run(args, **kw):
    p = subprocess.run(args, capture_output=True, text=True, timeout=120, **kw)
    return p.returncode, p.stdout, p.stderr


def write(path, text, mode=None):
    with open(path, "w") as f:
        f.write(text)
    if mode:
        os.chmod(path, mode)


# --- syms: a minimal ELF32 (header, .symtab, .strtab, section headers) ---------------------------
def make_elf(path):
    strtab = b"\0sub_00100000\0sub_00100010\0data\0label\0"
    def sym(name_off, value, info):
        return struct.pack("<IIIBBH", name_off, value, 0, info, 0, 1)
    symtab = sym(0, 0, 0) + sym(1, 0x00100011, 0x12) + sym(14, 0x00100000, 0x12) \
        + sym(27, 0x00200000, 0x11) + sym(32, 0x00100008, 0x10)
    off_sym = 52
    off_str = off_sym + len(symtab)
    shoff = (off_str + len(strtab) + 3) & ~3
    def sh(t, off, size, link, entsize):
        return struct.pack("<10I", 0, t, 0, 0, off, size, link, 0, 4, entsize)
    shdrs = sh(0, 0, 0, 0, 0) + sh(2, off_sym, len(symtab), 2, 16) + sh(3, off_str, len(strtab), 0, 0)
    hdr = b"\x7fELF\x01\x01\x01" + b"\0" * 9 + struct.pack(
        "<HHIIIIIHHHHHH", 2, 40, 1, 0x00100000, 0, shoff, 0, 52, 32, 0, 40, 3, 0)
    data = hdr + symtab + strtab
    data += b"\0" * (shoff - len(data)) + shdrs
    with open(path, "wb") as f:
        f.write(data)


def case_syms():
    elf = os.path.join(W, "t.elf")
    make_elf(elf)
    out = os.path.join(W, "syms.txt")
    rc, o, e = run([sys.executable, TOOL_PY, "syms", elf, out])
    got = open(out).read() if rc == 0 else e
    check("syms", rc == 0 and got == "0x00100000 sub_00100010\n0x00100010 sub_00100000\n",
          f"rc {rc}: {got!r}")


# --- summary --------------------------------------------------------------------------------------
LIBG = "/data/app/x/lib/arm64/libguest.so"


def make_dir(d, profile="p5-scene2"):
    if os.path.exists(d):
        shutil.rmtree(d)
    os.makedirs(d)
    write(os.path.join(d, "watch.txt"), "pid 4242 1.0\nstarted 2.0\nstopped window 12.0\nend ok 12.0\n")
    write(os.path.join(d, f"{profile}-1.guest.log"),
          "guest: image exec 0x00100000+0x00001000 end 0x00102000 entry 0x00100000 stack 0x4000\n"
          "guest: patch svc=3 tls=2 barrier=1 cond_svc_like=0 stub_bytes=64\n")
    win = "I OOT3D   : WINDOW {i} s: guest frames 1-60; ...; guest VBlanks 60.0 a second ({n})\n"
    write(os.path.join(d, f"{profile}-1.log"),
          win.format(i=1, n=60) + win.format(i=2, n=60)
          + "I OOT3D   : MEASURE interval 1: 60 frames in 2 s after 1 s warm-up; ...\n")
    write(os.path.join(d, "stat.txt"),
          "Performance counter statistics:\n\n#  count  event_name  # count / runtime\n"
          "       3  emulation-faults   # 0.3 /sec\n  12,000  context-switches   # 1 K/sec\n"
          "     600  page-faults        # 60 /sec\n\nTotal test time: 10.000000 seconds.\n")
    write(os.path.join(d, "code-syms.txt"), "0x00100000 sub_00100000\n0x00100800 sub_00100800\n")
    rows = []
    def add(n, ip, kern, dso, sym, pid=4242, tid=4243):
        rows.extend([f"{pid}\t{tid}\t{ip:x}\t{kern}\t{dso}\t{sym}"] * n)
    add(30, 0x00100804, 0, "unknown", "unknown")          # game, sub_00100800
    add(10, 0x00100100, 0, "unknown", "unknown", tid=4244)  # game, sub_00100000
    add(5, 0x01000010, 0, "unknown", "unknown")           # hle, the stubs
    add(20, 0x60001000, 0, LIBG, "svc_dispatch")          # hle
    add(25, 0xffffffc008010000, 1, "[kernel.kallsyms]", "futex_wait")  # kernel
    add(4, 0xf7a22100, 0, "[vdso]", "unknown")            # other, named
    add(6, 0x09000000, 0, "unknown", "unknown")           # other, no known mapping
    add(2, 0x00100804, 0, "unknown", "unknown", pid=999)  # another pid: left out
    write(os.path.join(d, "samples.tsv"), "\n".join(rows) + "\n")


def summary(d, profile="p5-scene2"):
    return run([sys.executable, TOOL_PY, "summary", profile, d])


def case_summary():
    d = os.path.join(W, "sum")
    make_dir(d)
    rc, o, e = summary(d)
    lines = o.strip().split("\n")
    want_last = "profile: p5-scene2 game 40.0% hle 25.0% kernel 25.0% other 10.0% samples 100"
    check("summary last line", rc == 0 and lines[-1] == want_last, f"rc {rc}: {lines[-1]!r} {e}")
    for want in ("profile: 100 samples on the guest's 2 threads (pid 4242); 2 of other pids left out",
                 "profile: 6 samples in no known mapping (counted as other)",
                 "profile:    30.0%       30  game   sub_00100800",
                 "profile:    25.0%       25  kernel futex_wait",
                 "profile:    20.0%       20  hle    svc_dispatch",
                 "profile:    10.0%       10  game   sub_00100000",
                 "profile:     6.0%        6  other  [no known mapping]",
                 "profile:     5.0%        5  hle    [patch stubs]",
                 "profile:     4.0%        4  other  [vdso]",
                 "profile: stat over 10.0 s = 600 VBlanks (60.00 a second from the app's WINDOW lines)",
                 "profile: emulation-faults 3 (0.01 a VBlank)",
                 "profile: context-switches 12000 (20.00 a VBlank)",
                 "profile: page-faults 600 (1.00 a VBlank)"):
        check(f"summary has [{want}]", want in lines, "\n".join(lines))


def case_missing():
    breaks = {
        "watch.txt": lambda d: os.remove(os.path.join(d, "watch.txt")),
        "pid": lambda d: write(os.path.join(d, "watch.txt"), "end ok 1.0\n"),
        "guest.log": lambda d: os.remove(os.path.join(d, "p5-scene2-1.guest.log")),
        "stub_bytes": lambda d: write(os.path.join(d, "p5-scene2-1.guest.log"),
                                      "guest: image exec 0x00100000+0x00001000 end\n"),
        "app log": lambda d: write(os.path.join(d, "p5-scene2-1.log"), "nothing\n"),
        "stat event": lambda d: write(os.path.join(d, "stat.txt"),
                                      "  1 context-switches\n  2 page-faults\nTotal test time: 1.0 seconds.\n"),
        "stat time": lambda d: write(os.path.join(d, "stat.txt"),
                                     "  0 emulation-faults\n  1 context-switches\n  2 page-faults\n"),
        "syms": lambda d: write(os.path.join(d, "code-syms.txt"), ""),
        "samples": lambda d: os.remove(os.path.join(d, "samples.tsv")),
        "malformed": lambda d: write(os.path.join(d, "samples.tsv"), "4242\t1\tzz\n"),
        "no guest sample": lambda d: write(os.path.join(d, "samples.tsv"),
                                           "1\t1\t100000\t0\tunknown\tunknown\n"),
    }
    for name, brk in breaks.items():
        d = os.path.join(W, "miss")
        make_dir(d)
        brk(d)
        rc, o, e = summary(d)
        lines = o.strip().split("\n")
        check(f"missing-{name}", rc == 1 and lines[-1].startswith("profile: ERROR ")
              and not any(x.startswith("profile: p5-scene2 game") for x in lines),
              f"rc {rc}: {o!r} {e!r}")


# --- the device watcher, on the host ---------------------------------------------------------------
def watcher_text():
    t = open(TOOL_SH).read()
    a = t.index("cat >\"$OUT/watch.sh\" <<'EOF'\n") + len("cat >\"$OUT/watch.sh\" <<'EOF'\n")
    return t[a:t.index("\nEOF\n", a) + 1]


FAKE_SP = r'''#!/usr/bin/env python3
import os, signal, sys, time
open(os.environ["FAKE"] + "/sp-calls.txt", "a").write(" ".join(sys.argv[1:]) + "\n")
def done(*_):
    out = sys.argv[sys.argv.index("-o") + 1]
    open(out, "w").write("x\n")
    open(os.environ["FAKE"] + "/sp-calls.txt", "a").write("INT " + sys.argv[1] + "\n")
    sys.exit(0)
signal.signal(signal.SIGINT, done)
for _ in range(600):
    time.sleep(0.05)
sys.exit(3)
'''


def watch_case(name, skip, lines, want_rc, want_pid, want_end):
    d = os.path.join(W, name)
    if os.path.exists(d):
        shutil.rmtree(d)
    os.makedirs(os.path.join(d, "bin"))
    write(os.path.join(d, "watch.sh"), watcher_text())
    write(os.path.join(d, "bin", "simpleperf"), FAKE_SP, 0o755)
    # the fake logcat: the lines with 0.6 s between them, then it waits to be killed
    body = "".join(f"echo '{l}'; sleep 0.6\n" for l in lines)
    write(os.path.join(d, "bin", "logcat"), "#!/bin/sh\n" + body + "exec sleep 30\n", 0o755)
    env = dict(os.environ, PATH=os.path.join(d, "bin") + ":" + os.environ["PATH"], FAKE=d)
    rc, o, e = run(["sh", os.path.join(d, "watch.sh"), str(skip), "30"], env=env)
    watch = open(os.path.join(d, "watch.txt")).read() if os.path.exists(os.path.join(d, "watch.txt")) else ""
    calls = open(os.path.join(d, "sp-calls.txt")).read() if os.path.exists(os.path.join(d, "sp-calls.txt")) else ""
    ok = rc == want_rc and f"end {want_end}" in watch
    if want_pid:
        ok = ok and f"pid {want_pid} " in watch and f"record -p {want_pid} -f 1000 -o perf.data" in calls \
            and f"stat -p {want_pid} -e emulation-faults,context-switches,page-faults -o stat.txt" in calls \
            and "INT record" in calls and "INT stat" in calls and "stopped window" in watch \
            and os.path.exists(os.path.join(d, "perf.data")) and os.path.exists(os.path.join(d, "stat.txt"))
    else:
        ok = ok and calls == ""
    check(name, ok, f"rc {rc}, watch [{watch}], simpleperf calls [{calls}]")


RUN1 = ["I/OOT3D ( 1): guest started: /x/libguest.so pid 111 (spawn 0), image code.elf",
        "I/OOT3D ( 1): LATE: window origin 1 ns CLOCK_MONOTONIC",
        "I/OOT3D ( 1): MEASURE interval 1: 60 frames in 1 s after 1 s warm-up",
        "I/OOT3D ( 1): END ok: frames read 60"]
RUN2 = [l.replace("pid 111", "pid 222") for l in RUN1]


def case_watch():
    watch_case("watch-skip", 1, RUN1 + RUN2, 0, 222, "ok")
    watch_case("watch-first", 0, RUN1, 0, 111, "ok")
    watch_case("watch-early", 0, [RUN1[0], RUN1[3]], 1, None, "the run ended before its window")


# --- the whole script against a fake adb ----------------------------------------------------------
FAKE_ADB = r'''#!/bin/sh
[ "$1" = -s ] && shift 2
echo "$*" >>"$FAKE/adb-calls.txt"
case $1 in
  devices) printf 'List of devices attached\nSER1 device usb:1 product:rk3568_u model:RG_DS\nCC device product:sabrina\n' ;;
  push) exit 0 ;;
  pull) f=$FAKE/dev/$(basename "$2"); [ -f "$f" ] || exit 1; cp "$f" "$3" ;;
  shell) [ "$*" = "shell id -u" ] && cat "$FAKE/uid" ;;
esac
exit 0
'''
FAKE_MEASURE = r'''#!/bin/sh
# stub device-measure.sh: <profile> 1 ... --out <dir>
echo "$*" >"$FAKE/measure-args.txt"
p=$1; out=
while [ $# -gt 0 ]; do [ "$1" = --out ] && out=$2; shift; done
cp "$FAKE/src/$p-1.log" "$FAKE/src/$p-1.guest.log" "$out/"
cat "$FAKE/measure-last"
'''
FAKE_EXTRACT = '#!/bin/sh\ncp "$FAKE/src/samples.tsv" "$2"\n'


def flow_case(name, want_ok, tweak=None):
    d = os.path.join(W, name)
    if os.path.exists(d):
        shutil.rmtree(d)
    os.makedirs(os.path.join(d, "dev"))
    make_dir(os.path.join(d, "src"))
    for f in ("watch.txt", "stat.txt"):
        shutil.copy(os.path.join(d, "src", f), os.path.join(d, "dev", f))
    write(os.path.join(d, "dev", "perf.data"), "PERFILE2\n")
    write(os.path.join(d, "uid"), "0\n")
    write(os.path.join(d, "measure-last"), "perf: CHECK p5-scene2 same\nMEASURE-RUN: 1 of 1 p5-scene2 x\n")
    write(os.path.join(d, "adb"), FAKE_ADB, 0o755)
    write(os.path.join(d, "measure"), FAKE_MEASURE, 0o755)
    write(os.path.join(d, "extract"), FAKE_EXTRACT, 0o755)
    make_elf(os.path.join(d, "code.elf"))
    if tweak:
        tweak(d)
    out = os.path.join(d, "out dir")  # a space, as in the checkout's path
    env = dict(os.environ, FAKE=d, DM_ADB=os.path.join(d, "adb"), DP_MEASURE=os.path.join(d, "measure"),
               DP_EXTRACT=os.path.join(d, "extract"), DP_ELF=os.path.join(d, "code.elf"),
               DP_POLL="1", DP_SETTLE="2")
    env.pop("ANDROID_SERIAL", None)
    rc, o, e = run(["sh", TOOL_SH, "p5-scene2", "--extra", "--ei x 1", "--out", out], env=env)
    last = o.strip().split("\n")[-1] if o.strip() else ""
    if want_ok:
        margs = open(os.path.join(d, "measure-args.txt")).read() if os.path.exists(os.path.join(d, "measure-args.txt")) else ""
        ok = rc == 0 and last == "profile: p5-scene2 game 40.0% hle 25.0% kernel 25.0% other 10.0% samples 100" \
            and os.path.exists(os.path.join(out, "profile.txt")) and "p5-scene2 1 --extra" in margs \
            and f"--out {out}" in margs
    else:
        ok = rc == 1 and last.startswith("profile: ERROR ") and "game 40.0%" not in o
    check(name, ok, f"rc {rc}, last [{last}], stderr [{e.strip()[-300:]}]")


def case_flow():
    flow_case("flow-ok", True)
    flow_case("flow-not-root", False, lambda d: write(os.path.join(d, "uid"), "2000\n"))
    flow_case("flow-no-window", False,
              lambda d: write(os.path.join(d, "dev", "watch.txt"), "pid 4242 1\nend timeout 9\n"))
    flow_case("flow-measure-failed", False,
              lambda d: write(os.path.join(d, "measure-last"), "MEASURE-RUN: 0 of 1 p5-scene2 x\n"))
    flow_case("flow-no-perf-data", False, lambda d: os.remove(os.path.join(d, "dev", "perf.data")))


def main():
    if os.path.exists(W):
        shutil.rmtree(W)
    os.makedirs(W)
    case_syms()
    case_summary()
    case_missing()
    case_watch()
    case_flow()
    for f in fails:
        print(f)
    if fails:
        print(f"DEVICE PROFILE CHECK: FAIL {len(fails)} of {cases} cases")
        return 1
    print(f"DEVICE PROFILE CHECK: PASS {cases} cases")
    return 0


if __name__ == "__main__":
    sys.exit(main())
