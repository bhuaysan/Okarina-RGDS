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
The call graph (item 116, slice 2):
  gsyms         a fake llvm-nm (DP_NM): sized code symbols only, our sources from `runtime/` on, the
                rest with an empty file, Thumb bit cleared, sorted
  split         samples with chains and guest-funcs.txt: every part of the split (game code with
                its fault's kernel sample, a libc leaf and a [vdso] leaf given to their runtime
                caller, a futex kernel sample to threads.cpp, the write-fault handler and its
                mprotect, a libc leaf with no runtime caller, a kernel sample with no user frame)
                with exact shares, ms from task-clock, threads, the top 3 line
  split-*       guest-funcs.txt with no task-clock in stat.txt, a malformed chain frame: ERROR
  watch-cg      the watcher with a call graph: `--call-graph dwarf,8192` on the record, guest.exe
                copied from /proc/<pid>/exe
  flow-cg       device-profile.sh --call-graph dwarf,8192: not passed to the measure, passed to the
                watcher, guest.exe pulled, gsyms run, the split printed; flow-cg-no-exe: ERROR;
  usage-*       --call-graph with a bad or no value: exit 2 before anything runs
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


# --- the call graph: gsyms and the split -----------------------------------------------------------
FAKE_NM = r'''#!/bin/sh
# fake llvm-nm -l -S -C --defined-only <file>: the options and the file are checked
[ "$1 $2 $3 $4" = "-l -S -C --defined-only" ] && [ -f "$5" ] || exit 1
printf '60001001 00000100 T dsp_audio_frame()\t/home/x y/runtime/hle/ipc_dsp.cpp:710\n'
printf '60000500 00000040 t memcpy\n'
printf '60000400 00000000 t zero_size()\t/w/runtime/hle/svc.cpp:1\n'
printf '60000300 00000010 D data_object\t/w/runtime/hle/svc.cpp:2\n'
printf '60002000 00000100 t (anonymous namespace)::hand_over()\truntime/hle/threads.cpp:312\n'
printf '60003000 00000010 W pthread_cond_wait\tbionic/libc/bionic/pthread_cond.cpp:9\n'
'''
GSYMS_WANT = ("0x60000500 0x40\t\tmemcpy\n"
              "0x60001000 0x100\truntime/hle/ipc_dsp.cpp\tdsp_audio_frame()\n"
              "0x60002000 0x100\truntime/hle/threads.cpp\t(anonymous namespace)::hand_over()\n"
              "0x60003000 0x10\t\tpthread_cond_wait\n")


def case_gsyms():
    d = os.path.join(W, "gsyms")
    os.makedirs(d)
    write(os.path.join(d, "nm"), FAKE_NM, 0o755)
    write(os.path.join(d, "guest.exe"), "x")
    out = os.path.join(d, "funcs.txt")
    rc, o, e = run([sys.executable, TOOL_PY, "gsyms", os.path.join(d, "guest.exe"), out],
                   env=dict(os.environ, DP_NM=os.path.join(d, "nm")))
    got = open(out).read() if rc == 0 else e
    check("gsyms", rc == 0 and got == GSYMS_WANT, f"rc {rc}: {got!r}")


GUEST_FUNCS = ("0x60001000 0x100\truntime/hle/ipc_dsp.cpp\tdsp_audio_frame()\n"
               "0x60002000 0x100\truntime/hle/threads.cpp\t(anonymous namespace)::hand_over()\n"
               "0x60003000 0x100\truntime/hle/capture.cpp\t(anonymous namespace)::on_sigsegv(int, siginfo*, void*)\n"
               "0x60003100 0x80\truntime/hle/capture.cpp\t(anonymous namespace)::unguard(unsigned int)\n"
               "0x60003200 0x80\truntime/hle/capture.cpp\t(anonymous namespace)::record_changes()\n"
               "0x60004000 0x40\t\tmemcpy\n"
               "0x60004100 0x40\t\t__futex_wait_ex\n"
               "0x60004200 0x40\t\tmprotect\n")
STAT_TASK = "1,200.000000(ms)  task-clock         # 0.120 cpus used\n"


def make_split_dir(d):
    make_dir(d)
    write(os.path.join(d, "guest-funcs.txt"), GUEST_FUNCS)
    st = open(os.path.join(d, "stat.txt")).read()
    write(os.path.join(d, "stat.txt"), st.replace("\nTotal test time", "  " + STAT_TASK + "\nTotal test time"))
    rows = []
    K = "[kernel.kallsyms]"
    def add(n, ip, kern, dso, sym, chain=(), tid=4243):
        c = "\x1e".join("\x1f".join((f"{a:x}", str(k), ds, sy)) for a, k, ds, sy in chain)
        rows.extend([f"4242\t{tid}\t{ip:x}\t{kern}\t{dso}\t{sym}\t{c}"] * n)
    add(30, 0x00100804, 0, "unknown", "unknown")                                   # game code
    add(5, 0xffffffc008011000, 1, K, "do_page_fault",                              # its fault
        [(0xffffffc008012000, 1, K, "el0_da"), (0xffffffc008013000, 1, K, "el0_sync_compat"),
         (0x00100804, 0, "unknown", "unknown")])
    add(10, 0x60004010, 0, LIBG, "memcpy", [(0x60001050, 0, LIBG, "dsp_audio_frame()")])
    add(10, 0x60001010, 0, LIBG, "dsp_audio_frame()")
    add(15, 0xffffffc008014000, 1, K, "finish_task_switch",
        [(0xffffffc008015000, 1, K, "futex_wait"), (0xffffffc008019000, 1, K, "invoke_syscall"),
         (0xffffffc008016000, 1, K, "el0_svc_compat"),
         (0x60004110, 0, LIBG, "__futex_wait_ex"), (0x60002050, 0, LIBG, "hand_over()")], tid=4244)
    add(6, 0x60003010, 0, LIBG, "on_sigsegv", [(0xffff0500, 0, "[sigpage]", "unknown"),
                                               (0x00100804, 0, "unknown", "unknown")])
    add(4, 0xffffffc008017000, 1, K, "mprotect_fixup",
        [(0xffffffc008016000, 1, K, "el0_svc_compat"), (0x60004210, 0, LIBG, "mprotect"),
         (0x60003110, 0, LIBG, "unguard"), (0x60003020, 0, LIBG, "on_sigsegv")])
    add(5, 0xf7a22100, 0, "[vdso]", "unknown", [(0x60003210, 0, LIBG, "record_changes")])
    add(5, 0x60004020, 0, LIBG, "memcpy")
    add(5, 0xffffffc008018000, 1, K, "irq_handler")
    add(5, 0x01000010, 0, "unknown", "unknown")
    write(os.path.join(d, "samples.tsv"), "\n".join(rows) + "\n")


SPLIT_WANT = (
    "profile: split by part (call chains): 100 samples, the threads' CPU time 2.00 ms a VBlank (task-clock)",
    "profile: part  35.0%   0.70 ms  user      30 kernel       5  game code",
    "profile:      kernel paths: do_page_fault 5.0%",
    "profile: part  20.0%   0.40 ms  user      20 kernel       0  ipc_dsp.cpp",
    "profile:      leaves: dsp_audio_frame() 10.0%; memcpy 10.0%",
    "profile: part  15.0%   0.30 ms  user       0 kernel      15  threads.cpp",
    "profile:      kernel paths: futex_wait > finish_task_switch 15.0%",
    "profile: part  10.0%   0.20 ms  user       6 kernel       4  capture.cpp write faults",
    "profile:      leaves: on_sigsegv 6.0%; mprotect_fixup 4.0%",
    "profile: part   5.0%   0.10 ms  user       5 kernel       0  capture.cpp",
    "profile: part   5.0%   0.10 ms  user       0 kernel       5  kernel, no user frame",
    "profile: part   5.0%   0.10 ms  user       5 kernel       0  no runtime caller: libguest.so (libc)",
    "profile: part   5.0%   0.10 ms  user       5 kernel       0  patch stubs",
    "profile: kernel samples with no user frame (unattributed): 5 of 29 kernel samples, 5.0% of all",
    "profile: thread 4243  85.0%   1.70 ms: game code 35.0%; ipc_dsp.cpp 20.0%; capture.cpp write faults 10.0%",
    "profile: thread 4244  15.0%   0.30 ms: threads.cpp 15.0%",
    "profile: split top 3: game code 0.70 ms 35.0%; ipc_dsp.cpp 0.40 ms 20.0%; threads.cpp 0.30 ms 15.0%",
    "profile: p5-scene2 game 30.0% hle 36.0% kernel 29.0% other 5.0% samples 100",
)


def case_split():
    d = os.path.join(W, "split")
    make_split_dir(d)
    rc, o, e = summary(d)
    lines = o.strip().split("\n")
    for want in SPLIT_WANT:
        check(f"split has [{want}]", rc == 0 and want in lines, f"rc {rc} {e}\n" + "\n".join(lines))
    check("split last line", lines[-1] == SPLIT_WANT[-1], lines[-1])
    # without guest-funcs.txt the same samples (7 fields) give the flat summary only
    os.remove(os.path.join(d, "guest-funcs.txt"))
    rc, o, e = summary(d)
    check("split off without guest-funcs.txt", rc == 0 and "split" not in o
          and o.strip().split("\n")[-1] == SPLIT_WANT[-1], o)
    for name, brk in {
        "no task-clock": lambda d: write(os.path.join(d, "stat.txt"), open(os.path.join(d, "stat.txt"))
                                         .read().replace(STAT_TASK, "")),
        "bad frame": lambda d: write(os.path.join(d, "samples.tsv"),
                                     "4242\t1\t100000\t0\tunknown\tunknown\t60001000\x1f0\n"),
    }.items():
        make_split_dir(d)
        brk(d)
        rc, o, e = summary(d)
        lines = o.strip().split("\n")
        check(f"split-{name}", rc == 1 and lines[-1].startswith("profile: ERROR ")
              and "profile: part" not in o, f"rc {rc}: {o!r}")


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


def watch_case(name, skip, lines, want_rc, want_pid, want_end, cg=None):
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
    rc, o, e = run(["sh", os.path.join(d, "watch.sh"), str(skip), "30"] + ([cg] if cg else []), env=env)
    watch = open(os.path.join(d, "watch.txt")).read() if os.path.exists(os.path.join(d, "watch.txt")) else ""
    calls = open(os.path.join(d, "sp-calls.txt")).read() if os.path.exists(os.path.join(d, "sp-calls.txt")) else ""
    ok = rc == want_rc and f"end {want_end}" in watch
    if want_pid:
        rec = f"record -p {want_pid} -f 1000 -o perf.data" + (f" --call-graph {cg}\n" if cg else "\n")
        exe = os.path.join(d, "guest.exe")
        ok = ok and f"pid {want_pid} " in watch and rec in calls \
            and f"stat -p {want_pid} -e emulation-faults,context-switches,page-faults,task-clock -o stat.txt" in calls \
            and "INT record" in calls and "INT stat" in calls and "stopped window" in watch \
            and os.path.exists(os.path.join(d, "perf.data")) and os.path.exists(os.path.join(d, "stat.txt")) \
            and (os.path.getsize(exe) > 0 if cg else not os.path.exists(exe))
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
    me = os.getpid()  # a pid whose /proc/<pid>/exe exists: the watcher copies it as guest.exe
    watch_case("watch-cg", 0, [l.replace("pid 111", f"pid {me}") for l in RUN1], 0, me, "ok",
               cg="dwarf,8192")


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


def flow_case(name, want_ok, tweak=None, cg=None):
    d = os.path.join(W, name)
    if os.path.exists(d):
        shutil.rmtree(d)
    os.makedirs(os.path.join(d, "dev"))
    (make_split_dir if cg else make_dir)(os.path.join(d, "src"))
    if cg:
        write(os.path.join(d, "dev", "guest.exe"), "x")
        write(os.path.join(d, "nm"), FAKE_NM, 0o755)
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
               DP_POLL="1", DP_SETTLE="2", DP_NM=os.path.join(d, "nm"))
    env.pop("ANDROID_SERIAL", None)
    args = ["--extra", "--ei x 1"] + (["--call-graph", cg] if cg else []) + ["--out", out]
    rc, o, e = run(["sh", TOOL_SH, "p5-scene2"] + args, env=env)
    last = o.strip().split("\n")[-1] if o.strip() else ""
    want_last = SPLIT_WANT[-1] if cg else \
        "profile: p5-scene2 game 40.0% hle 25.0% kernel 25.0% other 10.0% samples 100"
    if want_ok:
        margs = open(os.path.join(d, "measure-args.txt")).read() if os.path.exists(os.path.join(d, "measure-args.txt")) else ""
        acalls = open(os.path.join(d, "adb-calls.txt")).read()
        ok = rc == 0 and last == want_last \
            and os.path.exists(os.path.join(out, "profile.txt")) and "p5-scene2 1 --extra" in margs \
            and f"--out {out}" in margs and "--call-graph" not in margs \
            and (f"watch.sh 0 3600 {cg}" if cg else "watch.sh 0 3600\n") in acalls \
            and (("profile: split top 3: " in o) == bool(cg))
    else:
        ok = rc == 1 and last.startswith("profile: ERROR ") and want_last[-40:] not in o
    check(name, ok, f"rc {rc}, last [{last}], stderr [{e.strip()[-300:]}]")


def case_flow():
    flow_case("flow-ok", True)
    flow_case("flow-not-root", False, lambda d: write(os.path.join(d, "uid"), "2000\n"))
    flow_case("flow-no-window", False,
              lambda d: write(os.path.join(d, "dev", "watch.txt"), "pid 4242 1\nend timeout 9\n"))
    flow_case("flow-measure-failed", False,
              lambda d: write(os.path.join(d, "measure-last"), "MEASURE-RUN: 0 of 1 p5-scene2 x\n"))
    flow_case("flow-no-perf-data", False, lambda d: os.remove(os.path.join(d, "dev", "perf.data")))
    flow_case("flow-cg", True, cg="dwarf,8192")
    flow_case("flow-cg-no-exe", False, lambda d: os.remove(os.path.join(d, "dev", "guest.exe")),
              cg="dwarf,8192")
    for name, bad in (("lbr", ["--call-graph", "lbr"]), ("dwarf-x", ["--call-graph", "dwarf,8k"]),
                      ("dwarf-empty", ["--call-graph", "dwarf,"]), ("no-value", ["--call-graph"])):
        d = os.path.join(W, "usage-" + name)
        os.makedirs(d)
        rc, o, e = run(["sh", TOOL_SH, "p5-scene2", "--out", d] + bad,
                       env=dict(os.environ, DM_ADB="/nonexistent", FAKE=d))
        check(f"usage-{name}", rc == 2 and "usage:" in e and o == "", f"rc {rc}: {o!r} {e!r}")


def main():
    if os.path.exists(W):
        shutil.rmtree(W)
    os.makedirs(W)
    case_syms()
    case_summary()
    case_missing()
    case_gsyms()
    case_split()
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
