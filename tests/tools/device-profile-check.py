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
The app's render thread (round 166, ROADMAP item 107; --target app):
  app-gsyms     gsyms on the app's library: sources from `runtime/` and `app/jni/` on
  app-extract   extract --addr: the 8th column and the 5th chain field are the function's address
                (a fake report library); without --addr the format is the old one
  app-summary   samples of the render thread (another thread's left out) in every part - ours by
                source file and function, the driver, libc and kernel by the function of ours that
                called them, kernel by the user function that entered it, no user frame, other -
                with exact shares, ms a frame and us a draw, and the last line
  app-missing-* each input of the app summary broken: ERROR last, exit 1, no profile line
  app-watch-*   the watcher with target app: the tid of the measured run's `render tid <n>` (skip 1:
                the second run's), `record -t <tid>` and `stat -t <tid>`, never -p, no guest.exe;
                a `guest started` line with no render tid: `end the app's log has no render tid`,
                no simpleperf
  dfuncs        (round 245) a stripped library's functions from its FDEs, named by the exports that start
                in them (several joined), else fn_<start>; FDEs of no length dropped; none: exit 1
  tree          (round 245) the callee tree below each call site of ours: exact shares and us a draw,
                a leaf's file address from the library's load bias, kernel frames, the flat list,
                the threshold (tree-min); a table without its header or a guest profile: ERROR
  app-flow-*    device-profile.sh --target app: the watcher gets `app`, the app's library comes from
                beside --apk, extract gets --addr, no code.elf is needed, --target is not passed to
                the measure; no library, no tid, no --apk: ERROR; --target with another value: usage
Several events (round 252, ROADMAP item 151; --events, --target app only):
  ev-extract    extract --addr --events: the event's name and the sample's period as columns 9 and 10
  ev-summary    the app summary of a 10-column table: the time split from the cpu-cycles samples alone
                (the same lines as app-summary), then the events by part - cycles, instructions,
                IPC, a refill count and its rate per 1000 instructions, the other thread left out
  ev-missing-*  no instructions samples, a table mixing 8 and 10 columns: ERROR, no profile line
  ev-table      `device-profile.py events` on a bench's table: another program's dso as ours, the
                thread filter, the last line; a table without the event columns: ERROR
  ev-watch      the watcher with an event list: `record -t <tid> -e <list> -f 1000`
  ev-flow       device-profile.sh --events: the list goes to the watcher, not to the measure; extract
                gets --addr --events
  ev-usage-*    --events without cpu-cycles or instructions, with --target guest, with a bad
                character, an empty item or no value: exit 2 before anything runs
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
            and f"stat -p {want_pid} -e emulation-faults,context-switches,page-faults,task-clock,cpu-cycles,instructions -o stat.txt" in calls \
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
            and (f"watch.sh 0 3600 {cg} guest\n" if cg else "watch.sh 0 3600 - guest\n") in acalls \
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


# --- the app's render thread (round 166) ------------------------------------------------------------
LIBA = "/data/app/x/lib/arm64/liboot3d.so"
MALI = "/vendor/lib64/egl/libGLES_mali.so"
LIBCS = "/apex/com.android.runtime/lib64/bionic/libc.so"
K = "[kernel.kallsyms]"
FAKE_NM_APP = r'''#!/bin/sh
[ "$1 $2 $3 $4" = "-l -S -C --defined-only" ] && [ -f "$5" ] || exit 1
printf '0000000000010000 0000000000000200 T replay_draw(int)\t/w/x y/runtime/pica/draw.cpp:50\n'
printf '0000000000010400 0000000000000100 T upload_uniforms()\t/w/runtime/pica/uniforms.cpp:9\n'
printf '0000000000010800 0000000000000100 T std::something()\n'
printf '0000000000011000 0000000000000100 T run(void*)\t/w/app/jni/app.cpp:77\n'
'''
APP_FUNCS = ("0x00010000 0x200\truntime/pica/draw.cpp\treplay_draw(int)\n"
             "0x00010400 0x100\truntime/pica/uniforms.cpp\tupload_uniforms()\n"
             "0x00010800 0x100\t\tstd::something()\n"
             "0x00011000 0x100\tapp/jni/app.cpp\trun(void*)\n")


def fr(a, kern, dso, sym, addr=0):
    return "\x1f".join((f"{a:x}", str(kern), dso, sym, f"{addr:x}", f"{a & 0xfffff:x}"))


# fake llvm-symbolizer: --obj=<lib> --functions=none --basenames <addresses>; one `site_<addr>.cpp:7:1`
# block (and a blank line) for each address
FAKE_SYMBOLIZER = r'''#!/bin/sh
[ "$2 $3" = "--functions=none --basenames" ] && case $1 in --obj=*.so) ;; *) exit 1 ;; esac || exit 1
shift 3
for a in "$@"; do printf 'site_%s.cpp:7:1\n\n' "${a#0x}"; done
'''


def make_app_dir(d, profile="p5-scene1"):
    if os.path.exists(d):
        shutil.rmtree(d)
    os.makedirs(d)
    write(os.path.join(d, "watch.txt"), "tid 5000 1.0\nstarted 2.0\nstopped window 12.0\nend ok 12.0\n")
    write(os.path.join(d, f"{profile}-1.log"),
          "I OOT3D   : MEASURE interval 1: 100 frames in 4 s after 1 s warm-up; ...\n"
          "I OOT3D   : MEASURE stages, profile 1, mean ms per frame over 100 frames: wait 1.000 | "
          "replay: parse 1.000 draw 4.000 (arrays 0.500 config 0.500 gl 2.000 rest 1.000, 50.0 draws) "
          "flush 0.100 load 0.000\n")
    write(os.path.join(d, "stat.txt"), "Performance counter statistics:\n\n"
          "  2,000.000000(ms)  task-clock   # 0.5 cpus used\n\nTotal test time: 4.000000 seconds.\n")
    write(os.path.join(d, "app-funcs.txt"), APP_FUNCS)
    write(os.path.join(d, "app-lib.txt"), os.path.join(d, "lib.so") + "\n")
    write(os.path.join(d, "symbolizer"), FAKE_SYMBOLIZER, 0o755)
    rows = []

    def add(n, tid, ip, kern, dso, sym, symaddr, chain=()):
        c = "\x1e".join(chain)
        rows.extend([f"4999\t{tid}\t{ip:x}\t{kern}\t{dso}\t{sym}\t{c}\t{symaddr:x}"] * n)
    add(20, 5000, 0x7000010010, 0, LIBA, "replay_draw(int)", 0x10000)
    add(10, 5000, 0x7000010410, 0, LIBA, "upload_uniforms()", 0x10400)
    add(5, 5000, 0x7000010810, 0, LIBA, "std::something()", 0x10800)
    add(25, 5000, 0x7100001000, 0, MALI, "glDrawElements_impl", 0x1000,
        [fr(0x7000010020, 0, LIBA, "replay_draw(int)", 0x10000)])
    add(10, 5000, 0x7100002000, 0, MALI, "glUniform4fv_impl", 0x2000,
        [fr(0x7000010420, 0, LIBA, "upload_uniforms()", 0x10400),
         fr(0x7000011010, 0, LIBA, "run(void*)", 0x11000)])
    add(8, 5000, 0x7200000100, 0, LIBCS, "memcpy", 0x100,
        [fr(0x7000010030, 0, LIBA, "replay_draw(int)", 0x10000)])
    add(7, 5000, 0xffffffc008010000, 1, K, "futex_wait", 0,
        [fr(0xffffffc008011000, 1, K, "el0_svc", 0), fr(0x7100003000, 0, MALI, "ioctl_wrap", 0x3000),
         fr(0x7000010040, 0, LIBA, "replay_draw(int)", 0x10000)])
    add(5, 5000, 0xffffffc008020000, 1, K, "do_idle", 0)
    add(5, 5000, 0x7300000000, 0, "[vdso]", "unknown", 0)
    add(5, 5001, 0x7000010010, 0, LIBA, "replay_draw(int)", 0x10000)  # another thread: left out
    write(os.path.join(d, "samples.tsv"), "\n".join(rows) + "\n")


APP_LAST = 'profile: p5-scene1 app ours 36.8% driver 36.8% libc 8.4% kernel 12.6% other 5.3% samples 95'
APP_WANT = (
    'profile: 95 samples on the render thread (tid 5000), 5 of other threads left out, 50 with a call chain',
    "profile: task-clock 2000 ms over a 4 s window, 100 frames shown: 20.00 ms CPU a frame; draws a frame 50.0, 5000 in the window (the app's stages: draw 4.000 ms, of it gl 2.000 ms a frame)",
    "profile: the thread's clock and IPC unknown (no cpu-cycles and instructions in stat.txt)",
    'profile: ours    36.8%       35 samples   7.368 ms a frame   147.4 us a draw',
    'profile: driver  36.8%       35 samples   7.368 ms a frame   147.4 us a draw',
    'profile: libc     8.4%        8 samples   1.684 ms a frame    33.7 us a draw',
    'profile: kernel  12.6%       12 samples   2.526 ms a frame    50.5 us a draw',
    'profile: other    5.3%        5 samples   1.053 ms a frame    21.1 us a draw',
    'profile: top 10 leaf functions (share of all samples, ms a frame, us a draw)',
    'profile:    26.3%   5.263 ms   105.3 us  driver libGLES_mali.so:glDrawElements_impl',
    'profile:    21.1%   4.211 ms    84.2 us  ours   liboot3d.so:replay_draw(int)',
    'profile:    10.5%   2.105 ms    42.1 us  driver libGLES_mali.so:glUniform4fv_impl',
    'profile:    10.5%   2.105 ms    42.1 us  ours   liboot3d.so:upload_uniforms()',
    'profile:     8.4%   1.684 ms    33.7 us  libc   libc.so:memcpy',
    'profile:     7.4%   1.474 ms    29.5 us  kernel [kernel.kallsyms]:futex_wait',
    'profile:     5.3%   1.053 ms    21.1 us  kernel [kernel.kallsyms]:do_idle',
    'profile:     5.3%   1.053 ms    21.1 us  other  [vdso]:0x7300000000',
    'profile:     5.3%   1.053 ms    21.1 us  ours   liboot3d.so:std::something()',
    'profile: ours by source file',
    'profile:    21.1%   4.211 ms  draw.cpp',
    'profile:    10.5%   2.105 ms  uniforms.cpp',
    'profile:     5.3%   1.053 ms  (no source: static libc++ or generated)',
    'profile: ours, top 10 functions (self)',
    'profile:    21.1%   4.211 ms  draw.cpp: replay_draw(int)',
    'profile:    10.5%   2.105 ms  uniforms.cpp: upload_uniforms()',
    'profile:     5.3%   1.053 ms  (no source: static libc++ or generated): std::something()',
    'profile: driver, libc, kernel and other time by the function of ours that called it (top 10; share of all samples)',
    'profile:    42.1%   8.421 ms  draw.cpp: replay_draw(int)  [driver 26.3 libc 8.4 kernel 7.4 other 0.0]',
    'profile:    10.5%   2.105 ms  (no frame of ours on the chain)  [driver 0.0 libc 0.0 kernel 5.3 other 5.3]',
    'profile:    10.5%   2.105 ms  uniforms.cpp: upload_uniforms()  [driver 10.5 libc 0.0 kernel 0.0 other 0.0]',
    'profile: time below each call site in liboot3d.so (inclusive: what the call ran in the driver, libc, the kernel and elsewhere; top 20)',
    'profile:    26.3%   5.263 ms   105.3 us  site_1001f.cpp:7  [driver 26.3 libc 0.0 kernel 0.0 other 0.0]',
    'profile:    10.5%   2.105 ms    42.1 us  site_1041f.cpp:7  [driver 10.5 libc 0.0 kernel 0.0 other 0.0]',
    'profile:     8.4%   1.684 ms    33.7 us  site_1002f.cpp:7  [driver 0.0 libc 8.4 kernel 0.0 other 0.0]',
    'profile:     7.4%   1.474 ms    29.5 us  site_1003f.cpp:7  [driver 0.0 libc 0.0 kernel 7.4 other 0.0]',
    'profile: time below each call out of liboot3d.so (inclusive; the callee our function called, top 10)',
    'profile:    26.3%   5.263 ms   105.3 us  libGLES_mali.so:glDrawElements_impl',
    'profile:    10.5%   2.105 ms    42.1 us  libGLES_mali.so:glUniform4fv_impl',
    'profile:     8.4%   1.684 ms    33.7 us  libc.so:memcpy',
    'profile:     7.4%   1.474 ms    29.5 us  libGLES_mali.so:ioctl_wrap',
    'profile: driver, top 10 leaf functions',
    'profile:    26.3%  glDrawElements_impl',
    'profile:    10.5%  glUniform4fv_impl',
    'profile: kernel samples by the user function that entered the kernel (5 with no user frame)',
    'profile:     7.4%  driver: libGLES_mali.so:ioctl_wrap',
    'profile:     5.3%  (no user frame)',
    'profile: p5-scene1 app ours 36.8% driver 36.8% libc 8.4% kernel 12.6% other 5.3% samples 95',
)


def app_summary(d, profile="p5-scene1"):
    return run([sys.executable, TOOL_PY, "summary", profile, d],
               env=dict(os.environ, DP_SYMBOLIZER=os.path.join(d, "symbolizer")))


def case_app_summary():
    d = os.path.join(W, "appsum")
    make_app_dir(d)
    rc, o, e = app_summary(d)
    lines = o.strip().split("\n")
    want = list(APP_WANT)
    check("app-summary", rc == 0 and lines == want, f"rc {rc} {e}\n" + "\n".join(lines))
    # S33: with cpu-cycles and instructions in stat.txt the line gives the clock and the IPC
    # (3.0e9 cycles / 2000 ms = 1.50 GHz, 1.2e9 instructions / 3.0e9 cycles = 0.40)
    write(os.path.join(d, "stat.txt"), "Performance counter statistics:\n\n"
          "  2,000.000000(ms)  task-clock   # 0.5 cpus used\n"
          "  3,000,000,000  cpu-cycles   # 1.500 GHz\n"
          "  1,200,000,000  instructions   # 0.4 per cycle\n\nTotal test time: 4.000000 seconds.\n")
    rc, o, e = app_summary(d)
    lines = o.strip().split("\n")
    want[2] = "profile: the thread's clock 1.50 GHz (cpu-cycles / task-clock), IPC 0.40 (instructions / cpu-cycles)"
    check("app-summary-ghz-ipc", rc == 0 and lines == want, f"rc {rc} {e}\n" + "\n".join(lines))
    make_app_dir(d)
    breaks = {
        "watch": lambda d: os.remove(os.path.join(d, "watch.txt")),
        "app log": lambda d: write(os.path.join(d, "p5-scene1-1.log"), "nothing\n"),
        "stat": lambda d: write(os.path.join(d, "stat.txt"), "Total test time: 1.0 seconds.\n"),
        "funcs": lambda d: os.remove(os.path.join(d, "app-funcs.txt")),
        "funcs empty": lambda d: write(os.path.join(d, "app-funcs.txt"), ""),
        "samples": lambda d: os.remove(os.path.join(d, "samples.tsv")),
        "no addr": lambda d: write(os.path.join(d, "samples.tsv"), "4999\t5000\t100\t0\tunknown\tunknown\t\n"),
        "bad frame": lambda d: write(os.path.join(d, "samples.tsv"),
                                     "4999\t5000\t100\t0\tunknown\tunknown\t100\x1f0\t0\n"),
        "no sample of the tid": lambda d: write(os.path.join(d, "samples.tsv"),
                                                "4999\t1\t100\t0\tunknown\tunknown\t\t0\n"),
    }
    for name, brk in breaks.items():
        make_app_dir(d)
        brk(d)
        rc, o, e = app_summary(d)
        lines = o.strip().split("\n")
        check(f"app-missing-{name}", rc == 1 and lines[-1].startswith("profile: ERROR ")
              and not any(x.startswith("profile: p5-scene1 app") for x in lines), f"rc {rc}: {o!r} {e!r}")


FAKE_LIB = '''
class S:
    def __init__(self, **k): self.__dict__.update(k)
class ReportLib:
    def __init__(self): self.i = 0
    def SetLogSeverity(self, x): pass
    def SetRecordFile(self, x): pass
    def GetNextSample(self):
        self.i += 1
        return S(pid=7, tid=8, ip=0x100 + self.i, in_kernel=False, period=1000 * self.i) if self.i <= 2 else None
    def GetEventOfCurrentSample(self):
        return S(name="cpu-cycles" if self.i == 1 else "raw-l2d-cache-refill")
    def GetSymbolOfCurrentSample(self):
        return S(dso_name="/x/liboot3d.so", symbol_name="f", symbol_addr=0xf0)
    def GetCallChainOfCurrentSample(self):
        return S(nr=1, entries=[S(ip=0x200, symbol=S(dso_name="/x/libc.so", symbol_name="g", symbol_addr=0x1f0, vaddr_in_file=0x2f0))])
    def Close(self): pass
'''


def case_app_extract():
    d = os.path.join(W, "appext")
    os.makedirs(os.path.join(d, "lib"))
    write(os.path.join(d, "lib", "simpleperf_report_lib.py"), FAKE_LIB)
    env = dict(os.environ, DP_SIMPLEPERF_DIR=os.path.join(d, "lib"))
    write(os.path.join(d, "perf.data"), "x")
    o1, o2 = os.path.join(d, "a.tsv"), os.path.join(d, "b.tsv")
    rc1, _, e1 = run([sys.executable, TOOL_PY, "extract", os.path.join(d, "perf.data"), o1, "--addr"], env=env)
    rc2, _, e2 = run([sys.executable, TOOL_PY, "extract", os.path.join(d, "perf.data"), o2], env=env)
    a = open(o1).read() if rc1 == 0 else e1
    b = open(o2).read() if rc2 == 0 else e2
    check("app-extract --addr", a == "7\t8\t101\t0\t/x/liboot3d.so\tf\t200\x1f0\x1f/x/libc.so\x1fg\x1f1f0\x1f2f0\tf0\n"
          "7\t8\t102\t0\t/x/liboot3d.so\tf\t200\x1f0\x1f/x/libc.so\x1fg\x1f1f0\x1f2f0\tf0\n", repr(a))
    check("app-extract without --addr is the old format",
          b == "7\t8\t101\t0\t/x/liboot3d.so\tf\t200\x1f0\x1f/x/libc.so\x1fg\n"
          "7\t8\t102\t0\t/x/liboot3d.so\tf\t200\x1f0\x1f/x/libc.so\x1fg\n", repr(b))


def app_watch_case(name, skip, lines, want_rc, want_tid, want_end, ev=None):
    d = os.path.join(W, name)
    if os.path.exists(d):
        shutil.rmtree(d)
    os.makedirs(os.path.join(d, "bin"))
    write(os.path.join(d, "watch.sh"), watcher_text())
    write(os.path.join(d, "bin", "simpleperf"), FAKE_SP, 0o755)
    body = "".join(f"echo '{l}'; sleep 0.6\n" for l in lines)
    write(os.path.join(d, "bin", "logcat"), "#!/bin/sh\n" + body + "exec sleep 30\n", 0o755)
    env = dict(os.environ, PATH=os.path.join(d, "bin") + ":" + os.environ["PATH"], FAKE=d)
    rc, o, e = run(["sh", os.path.join(d, "watch.sh"), str(skip), "30", "-", "app"] + ([ev] if ev else []), env=env)
    watch = open(os.path.join(d, "watch.txt")).read() if os.path.exists(os.path.join(d, "watch.txt")) else ""
    calls = open(os.path.join(d, "sp-calls.txt")).read() if os.path.exists(os.path.join(d, "sp-calls.txt")) else ""
    ok = rc == want_rc and f"end {want_end}" in watch
    if want_tid:
        ok = ok and f"tid {want_tid} " in watch and "pid " not in watch \
            and f"record -t {want_tid} {f'-e {ev} ' if ev else ''}-f 1000 -o perf.data\n" in calls \
            and f"stat -t {want_tid} -e emulation-faults,context-switches,page-faults,task-clock,cpu-cycles,instructions -o stat.txt" in calls \
            and "-p " not in calls and "INT record" in calls and "INT stat" in calls \
            and not os.path.exists(os.path.join(d, "guest.exe"))
    else:
        ok = ok and calls == ""
    check(name, ok, f"rc {rc}, watch [{watch}], simpleperf calls [{calls}]")


def case_app_watch():
    r1 = [RUN1[0] + ", lever 0, render tid 1111"] + RUN1[1:]
    r2 = [RUN2[0] + ", lever 0, render tid 2222"] + RUN2[1:]
    app_watch_case("app-watch-first", 0, r1, 0, 1111, "ok")
    app_watch_case("app-watch-skip", 1, r1 + r2, 0, 2222, "ok")
    app_watch_case("app-watch-no-tid", 0, RUN1, 1, None, "the app's log has no render tid")
    # round 236: the app's line goes on after the tid (", state none" since the savestates)
    r3 = [RUN1[0] + ", lever 24, render tid 3333, state none"] + RUN1[1:]
    app_watch_case("app-watch-tid-then-state", 0, r3, 0, 3333, "ok")


def app_flow_case(name, want_ok, tweak=None, extra=None, ev=None):
    d = os.path.join(W, name)
    if os.path.exists(d):
        shutil.rmtree(d)
    os.makedirs(os.path.join(d, "dev"))
    os.makedirs(os.path.join(d, "build"))
    make_app_dir(os.path.join(d, "src"), "p5-scene1")
    shutil.copy(os.path.join(d, "src", "watch.txt"), os.path.join(d, "dev", "watch.txt"))
    shutil.copy(os.path.join(d, "src", "stat.txt"), os.path.join(d, "dev", "stat.txt"))
    write(os.path.join(d, "dev", "perf.data"), "PERFILE2\n")
    write(os.path.join(d, "build", "liboot3d.unstripped.so"), "x")
    write(os.path.join(d, "build", "oot3d.apk"), "x")
    write(os.path.join(d, "nm"), FAKE_NM_APP, 0o755)
    write(os.path.join(d, "uid"), "0\n")
    write(os.path.join(d, "measure-last"), "MEASURE-RUN: 1 of 1 p5-scene1 x\n")
    write(os.path.join(d, "adb"), FAKE_ADB, 0o755)
    write(os.path.join(d, "measure"), FAKE_MEASURE, 0o755)
    write(os.path.join(d, "extract"),
          '#!/bin/sh\necho "$*" >"$FAKE/extract-args.txt"\ncp "$FAKE/src/samples.tsv" "$2"\n', 0o755)
    # the stub measure copies <profile>-1.guest.log too
    write(os.path.join(d, "src", "p5-scene1-1.guest.log"), "x\n")
    if tweak:
        tweak(d)
    out = os.path.join(d, "out dir")
    env = dict(os.environ, FAKE=d, DM_ADB=os.path.join(d, "adb"), DP_MEASURE=os.path.join(d, "measure"),
               DP_EXTRACT=os.path.join(d, "extract"), DP_ELF=os.path.join(d, "no-such-code.elf"),
               DP_POLL="1", DP_SETTLE="2", DP_NM=os.path.join(d, "nm"),
               DP_SYMBOLIZER=os.path.join(d, "src", "symbolizer"))
    env.pop("ANDROID_SERIAL", None)
    env.pop("DP_APP_SO", None)
    args = extra if extra is not None else \
        ["--target", "app", "--apk", os.path.join(d, "build", "oot3d.apk"), "--out", out] \
        + (["--events", ev] if ev else [])
    rc, o, e = run(["sh", TOOL_SH, "p5-scene1"] + args, env=env)
    last = o.strip().split("\n")[-1] if o.strip() else ""
    if want_ok:
        rd = lambda n: open(os.path.join(d, n)).read() if os.path.exists(os.path.join(d, n)) else ""  # noqa: E731
        margs, acalls, eargs = rd("measure-args.txt"), rd("adb-calls.txt"), rd("extract-args.txt")
        rdo = lambda n: open(os.path.join(out, n)).read() if os.path.exists(os.path.join(out, n)) else ""  # noqa: E731
        ok = rc == 0 and last == APP_LAST and "--target" not in margs and "p5-scene1 1 --apk" in margs \
            and (f"watch.sh 1 3600 - app {ev}\n" if ev else "watch.sh 1 3600 - app\n") in acalls \
            and eargs.strip().endswith("samples.tsv --addr --events" if ev else "samples.tsv --addr") \
            and "--events" not in margs \
            and rdo("app-funcs.txt") == APP_FUNCS \
            and rdo("app-lib.txt") == os.path.join(d, "build", "liboot3d.unstripped.so") + "\n" \
            and not os.path.exists(os.path.join(out, "code-syms.txt"))
    else:
        ok = rc == 1 and last.startswith("profile: ERROR ") and "profile: p5-scene1 app" not in o
    check(name, ok, f"rc {rc}, last [{last}], stderr [{e.strip()[-300:]}]")


def case_app_flow():
    app_flow_case("app-flow", True)
    app_flow_case("app-flow-no-so", False, lambda d: os.remove(os.path.join(d, "build", "liboot3d.unstripped.so")))
    app_flow_case("app-flow-no-tid", False,
                  lambda d: write(os.path.join(d, "dev", "watch.txt"), "end the app's log has no render tid 9\n"))
    app_flow_case("app-flow-no-apk", False, extra=["--target", "app", "--out", os.path.join(W, "app-flow-no-apk", "o")])
    d = os.path.join(W, "usage-target")
    os.makedirs(d)
    rc, o, e = run(["sh", TOOL_SH, "p5-scene1", "--target", "gpu", "--out", d],
                   env=dict(os.environ, DM_ADB="/nonexistent", FAKE=d))
    check("usage-target", rc == 2 and "usage:" in e and o == "", f"rc {rc}: {o!r} {e!r}")


def case_app_gsyms():
    d = os.path.join(W, "appgsyms")
    os.makedirs(d)
    write(os.path.join(d, "nm"), FAKE_NM_APP, 0o755)
    write(os.path.join(d, "so"), "x")
    out = os.path.join(d, "funcs.txt")
    rc, o, e = run([sys.executable, TOOL_PY, "gsyms", os.path.join(d, "so"), out],
                   env=dict(os.environ, DP_NM=os.path.join(d, "nm")))
    got = open(out).read() if rc == 0 else e
    check("app-gsyms", got == APP_FUNCS, f"rc {rc}: {got!r}")


# round 245 (ROADMAP item 151): dfuncs names a stripped library's .eh_frame functions by its exports;
# tree gives each sample below a call of ours to that call site and the frames below it
FAKE_DWARFDUMP = r'''#!/bin/sh
[ "$1" = --eh-frame ] || exit 1
cat <<'X'
00000000 00000010 ffffffff CIE
00000014 00000010 00000018 FDE cie=00000000 pc=00002000...00002100
00000028 00000010 0000002c FDE cie=00000000 pc=00001000...00001100
0000003c 00000010 00000040 FDE cie=00000000 pc=00003000...00003000
X
'''
FAKE_DNM = r'''#!/bin/sh
[ "$1 $2" = "-D --defined-only" ] || exit 1
printf '%s\n' '0000000000001000 T glDrawElements' '0000000000001040 T glDrawElementsAlias' \
  '0000000000005000 T outside' '0000000000002000 D data_in_fn' '                 U memcpy'
'''
TREE_FUNCS = "# libGLES_mali.so\n0x1000 0x100\tglDrawElements\n0x2000 0x100\tfn_2000\n0x3000 0x10\tfn_3000\n"


def case_dfuncs():
    d = os.path.join(W, "dfuncs")
    os.makedirs(d)
    write(os.path.join(d, "dd"), FAKE_DWARFDUMP, 0o755)
    write(os.path.join(d, "nm"), FAKE_DNM, 0o755)
    write(os.path.join(d, "libGLES_mali.so"), "x")
    out = os.path.join(d, "f.txt")
    env = dict(os.environ, DP_DWARFDUMP=os.path.join(d, "dd"), DP_NM=os.path.join(d, "nm"))
    rc, o, e = run([sys.executable, TOOL_PY, "dfuncs", os.path.join(d, "libGLES_mali.so"), out], env=env)
    got = open(out).read() if os.path.exists(out) else ""
    want = "# libGLES_mali.so\n0x1000 0x100\tglDrawElements/glDrawElementsAlias\n0x2000 0x100\tfn_2000\n"
    check("dfuncs", rc == 0 and got == want, f"rc {rc} {e} {got!r}")
    write(os.path.join(d, "dd"), "#!/bin/sh\necho nothing\n", 0o755)
    rc, o, e = run([sys.executable, TOOL_PY, "dfuncs", os.path.join(d, "libGLES_mali.so"), out], env=env)
    check("dfuncs-no-fde", rc == 1 and "no FDE" in e, f"rc {rc} {e}")


def tree_run(d, *extra):
    return run([sys.executable, TOOL_PY, "tree", "p5-scene1", d, os.path.join(d, "funcs.txt")] + list(extra),
               env=dict(os.environ, DP_SYMBOLIZER=os.path.join(d, "symbolizer")))


def make_tree_dir(d):
    make_app_dir(d)
    write(os.path.join(d, "funcs.txt"), TREE_FUNCS)
    # 4 samples three driver levels deep, glDrawElements twice (recursion: once in the flat list); the
    # leaf's file address comes from the library's load bias
    row = "\t".join(("4999", "5000", "7100001050", "0", MALI, "unknown",
                     "\x1e".join((fr(0x7100002010, 0, MALI, "unknown"), fr(0x7100001010, 0, MALI, "unknown"),
                                  fr(0x7000010020, 0, LIBA, "replay_draw(int)", 0x10000))), "0"))
    with open(os.path.join(d, "samples.tsv"), "a") as f:
        f.write((row + "\n") * 4)


TREE_WANT = (
    "tree: 54 of 99 samples below a call out of liboot3d.so; per node: share of all samples, us a draw (5000 draws in the window, 100 frames shown), self share; children under 3 us a draw left out",
    "tree:  29.3%   117.2 us  self  0.0%  call site site_1001f.cpp:7",
    "tree:    29.3%   117.2 us  self 25.3%  glDrawElements",
    "tree:       4.0%    16.2 us  self  0.0%  fn_2000",
    "tree:         4.0%    16.2 us  self  4.0%  glDrawElements",
    "tree:  10.1%    40.4 us  self  0.0%  call site site_1041f.cpp:7",
    "tree:    10.1%    40.4 us  self 10.1%  fn_2000",
    "tree:   8.1%    32.3 us  self  0.0%  call site site_1002f.cpp:7",
    "tree:     8.1%    32.3 us  self  8.1%  libc.so:memcpy",
    "tree:   7.1%    28.3 us  self  0.0%  call site site_1003f.cpp:7",
    "tree:     7.1%    28.3 us  self  0.0%  fn_3000",
    "tree:       7.1%    28.3 us  self  0.0%  [kernel] el0_svc",
    "tree:         7.1%    28.3 us  self  7.1%  [kernel] futex_wait",
)


def case_tree():
    d = os.path.join(W, "tree")
    make_tree_dir(d)
    rc, o, e = tree_run(d)
    lines = o.strip().split("\n")
    check("tree", rc == 0 and tuple(lines[:len(TREE_WANT)]) == TREE_WANT
          and "tree:     4.0%    16.2 us  fn_2000" in lines and "tree:    29.3%   117.2 us  glDrawElements" in lines
          and lines[-1] == "tree: p5-scene1 roots 4 of 4 below 54 samples 99", f"rc {rc} {e}\n" + o)
    rc, o, e = tree_run(d, "30")
    lines = o.strip().split("\n")
    check("tree-min", rc == 0 and "tree:       4.0%    16.2 us  self  0.0%  fn_2000" not in lines
          and lines[-1] == "tree: p5-scene1 roots 3 of 4 below 54 samples 99", f"rc {rc} {e}\n" + o)
    # the stages line over 200 read frames (100 shown): the window has 10000 draws, half the us
    make_tree_dir(d)
    p = os.path.join(d, "p5-scene1-1.log")
    write(p, open(p).read().replace("over 100 frames", "over 200 frames"))
    rc, o, e = tree_run(d)
    lines = o.strip().split("\n")
    check("tree-read-frames", rc == 0 and len(lines) > 2
          and lines[2] == "tree:    29.3%    58.6 us  self 25.3%  glDrawElements", f"rc {rc} {e}\n" + o)
    rc, o, e = app_summary(d)
    check("app-summary-read-frames", rc == 0
          and "profile: driver  39.4%       39 samples   7.879 ms a frame    78.8 us a draw" in o.split("\n"),
          f"rc {rc} {e}\n" + o)
    for name, brk in (("no header", lambda: write(os.path.join(d, "funcs.txt"), "0x1000 0x10\tf\n")),
                      ("guest watch", lambda: write(os.path.join(d, "watch.txt"), "pid 1 1.0\nend ok 2\n"))):
        make_tree_dir(d)
        brk()
        rc, o, e = tree_run(d)
        check(f"tree-missing-{name}", rc == 1 and o.strip().split("\n")[-1].startswith("tree: ERROR "),
              f"rc {rc} {o!r}")


EV_LIST = "cpu-cycles,instructions,raw-l2d-cache-refill"
EV_WANT = [
    "profile: events by part (sums of the samples' periods; IPC = instructions / cpu-cycles, others per "
    "1000 instructions): cpu-cycles, instructions, raw-l2d-cache-refill",
    "profile: events ours   cycles 3500 instructions 2000 IPC 0.571  raw-l2d-cache-refill 10 (5.00/1k)",
    "profile: events driver cycles 3500 instructions 700 IPC 0.200  raw-l2d-cache-refill 35 (50.00/1k)",
    "profile: events libc   cycles 800 instructions 0 IPC 0.000  raw-l2d-cache-refill 0 (-/1k)",
    "profile: events kernel cycles 1200 instructions 0 IPC 0.000  raw-l2d-cache-refill 0 (-/1k)",
    "profile: events other  cycles 500 instructions 0 IPC 0.000  raw-l2d-cache-refill 0 (-/1k)",
    "profile: events all    cycles 9500 instructions 2700 IPC 0.284  raw-l2d-cache-refill 45 (16.67/1k)",
]


def make_ev_dir(d, extra=True):
    """make_app_dir's table with every sample a cpu-cycles sample of period 100, then (extra)
    instructions and L2 refill samples of ours and the driver, and one of another thread."""
    make_app_dir(d)
    p = os.path.join(d, "samples.tsv")
    rows = [r + "\tcpu-cycles\t100" for r in open(p).read().split("\n") if r]
    if extra:
        ours = f"4999\t5000\t7000010010\t0\t{LIBA}\treplay_draw(int)\t\t10000"
        drv = f"4999\t5000\t7100001000\t0\t{MALI}\tglDrawElements_impl\t\t1000"
        rows += [ours + "\tinstructions\t1000", ours + "\tinstructions\t1000", drv + "\tinstructions\t700",
                 ours + "\traw-l2d-cache-refill\t10", drv + "\traw-l2d-cache-refill\t35",
                 ours.replace("\t5000\t", "\t5001\t", 1) + "\tinstructions\t99999"]
    write(p, "\n".join(rows) + "\n")


def case_events():
    d = os.path.join(W, "evext")
    os.makedirs(os.path.join(d, "lib"))
    write(os.path.join(d, "lib", "simpleperf_report_lib.py"), FAKE_LIB)
    write(os.path.join(d, "perf.data"), "x")
    o = os.path.join(d, "a.tsv")
    rc, _, e = run([sys.executable, TOOL_PY, "extract", os.path.join(d, "perf.data"), o, "--addr", "--events"],
                   env=dict(os.environ, DP_SIMPLEPERF_DIR=os.path.join(d, "lib")))
    a = open(o).read() if rc == 0 else e
    fr_ = "200\x1f0\x1f/x/libc.so\x1fg\x1f1f0\x1f2f0"
    check("ev-extract", a == f"7\t8\t101\t0\t/x/liboot3d.so\tf\t{fr_}\tf0\tcpu-cycles\t1000\n"
          f"7\t8\t102\t0\t/x/liboot3d.so\tf\t{fr_}\tf0\traw-l2d-cache-refill\t2000\n", repr(a))

    d = os.path.join(W, "evsum")
    make_ev_dir(d)
    rc, o, e = app_summary(d)
    lines = o.strip().split("\n")
    want = list(APP_WANT[:-1]) + EV_WANT + [APP_WANT[-1]]
    want[0] = want[0].replace("5 of other threads", "6 of other threads")  # the other thread's instructions
    check("ev-summary", rc == 0 and lines == want, f"rc {rc} {e}\n" + "\n".join(lines))
    make_ev_dir(d, extra=False)
    rc, o, e = app_summary(d)
    lines = o.strip().split("\n")
    check("ev-missing-instructions", rc == 1 and lines[-1].startswith("profile: ERROR ")
          and "instructions" in lines[-1] and not any(x.startswith("profile: p5-scene1 app") for x in lines),
          f"rc {rc}: {o!r}")
    make_ev_dir(d)
    with open(os.path.join(d, "samples.tsv"), "a") as f:
        f.write(f"4999\t5000\t7000010010\t0\t{LIBA}\treplay_draw(int)\t\t10000\n")
    rc, o, e = app_summary(d)
    lines = o.strip().split("\n")
    check("ev-missing-mixed", rc == 1 and lines[-1].startswith("profile: ERROR ")
          and not any(x.startswith("profile: p5-scene1 app") for x in lines), f"rc {rc}: {o!r}")

    # the bench: its own binary is ours, liboot3d.so would be other; thread 7 only
    d = os.path.join(W, "evtable")
    os.makedirs(d)
    t = os.path.join(d, "s.tsv")
    b = "/data/local/tmp/b/s34-bench"
    write(t, "".join(f"7\t{tid}\t1\t{k}\t{dso}\tx\t\t0\t{ev}\t{n}\n" for tid, k, dso, ev, n in (
        (7, 0, b, "cpu-cycles", 400), (7, 0, b, "instructions", 200), (7, 0, MALI, "cpu-cycles", 600),
        (7, 0, MALI, "instructions", 120), (7, 0, MALI, "raw-l1i-cache-refill", 6), (7, 1, K, "cpu-cycles", 50),
        (7, 0, LIBA, "cpu-cycles", 10), (8, 0, MALI, "instructions", 5000))))
    rc, o, e = run([sys.executable, TOOL_PY, "events", t, "s34-bench", "7"])
    lines = o.strip().split("\n")
    want = ["profile: events by part (sums of the samples' periods; IPC = instructions / cpu-cycles, others per "
            "1000 instructions): cpu-cycles, instructions, raw-l1i-cache-refill",
            "profile: events ours   cycles 400 instructions 200 IPC 0.500  raw-l1i-cache-refill 0 (0.00/1k)",
            "profile: events driver cycles 600 instructions 120 IPC 0.200  raw-l1i-cache-refill 6 (50.00/1k)",
            "profile: events kernel cycles 50 instructions 0 IPC 0.000  raw-l1i-cache-refill 0 (-/1k)",
            "profile: events other  cycles 10 instructions 0 IPC 0.000  raw-l1i-cache-refill 0 (-/1k)",
            "profile: events all    cycles 1060 instructions 320 IPC 0.302  raw-l1i-cache-refill 6 (18.75/1k)",
            "events: s34-bench parts 4 samples 7"]
    check("ev-table", rc == 0 and lines == want, f"rc {rc} {e}\n" + "\n".join(lines))
    write(t, "7\t7\t1\t0\tx\tx\t\t0\n")
    rc, o, e = run([sys.executable, TOOL_PY, "events", t, "s34-bench"])
    check("ev-table-no-columns", rc == 1 and o.strip().startswith("events: ERROR "), f"rc {rc}: {o!r}")

    r1 = [RUN1[0] + ", lever 0, render tid 1111"] + RUN1[1:]
    app_watch_case("ev-watch", 0, r1, 0, 1111, "ok", ev=EV_LIST)
    app_flow_case("ev-flow", True, ev="cpu-cycles,instructions")
    for name, bad in (("no-cycles", ["--target", "app", "--events", "instructions,raw-l1d-cache-refill"]),
                      ("no-instructions", ["--target", "app", "--events", "cpu-cycles"]),
                      ("prefix-only", ["--target", "app", "--events", "cpu-cycles-x,instructions"]),
                      ("guest", ["--events", "cpu-cycles,instructions"]),
                      ("bad-char", ["--target", "app", "--events", "cpu-cycles,instructions;x"]),
                      ("empty-item", ["--target", "app", "--events", "cpu-cycles,,instructions"]),
                      ("no-value", ["--target", "app", "--events"])):
        d = os.path.join(W, f"ev-usage-{name}")
        os.makedirs(d)
        rc, o, e = run(["sh", TOOL_SH, "p5-scene1"] + bad + ["--out", d] if name != "no-value"
                       else ["sh", TOOL_SH, "p5-scene1"] + bad,
                       env=dict(os.environ, DM_ADB="/nonexistent", FAKE=d))
        check(f"ev-usage-{name}", rc == 2 and "usage:" in e and o == "", f"rc {rc}: {o!r} {e!r}")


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
    case_app_gsyms()
    case_app_extract()
    case_app_summary()
    case_app_watch()
    case_app_flow()
    case_dfuncs()
    case_tree()
    case_events()
    for f in fails:
        print(f)
    if fails:
        print(f"DEVICE PROFILE CHECK: FAIL {len(fails)} of {cases} cases")
        return 1
    print(f"DEVICE PROFILE CHECK: PASS {cases} cases")
    return 0


if __name__ == "__main__":
    sys.exit(main())
