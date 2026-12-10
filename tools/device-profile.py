#!/usr/bin/env python3
"""Round 160 (ROADMAP item 116, slice 1): the guest process's profile from tools/device-profile.sh.

  device-profile.py syms <code.elf> <out.txt>       code.elf's function symbols, "0x%08x <name>" sorted
  device-profile.py extract <perf.data> <out.tsv>   one line a sample: pid tid ip(hex) in-kernel dso symbol
                                                    chain (the NDK's simpleperf report library;
                                                    DP_SIMPLEPERF_DIR); chain: the sample's callers,
                                                    innermost first, frames split by \\x1e, each
                                                    ip(hex) \\x1f in-kernel \\x1f dso \\x1f symbol
                                                    (empty without --call-graph)
  device-profile.py gsyms <guest> <out.txt>         the guest binary's functions (llvm-nm -l -S -C of
                                                    the NDK, or DP_NM): "0x%08x 0x%x\\t<file>\\t<name>"
                                                    sorted; <file> from `runtime/` on for our sources,
                                                    empty for the rest (libc, libc++)
                                                    The app's library (--target app) goes through it
                                                    too: sources from `runtime/` or `app/jni/` on
  device-profile.py extract <perf.data> <out.tsv> --addr   the same with the start address of each
                                                    sample's and chain frame's function (an 8th
                                                    column for the sample; a frame's 5th field, and
                                                    its 6th: the instruction's address in the file)
  device-profile.py extract <perf.data> <out.tsv> --addr --events   (round 252) and two more columns:
                                                    the sample's event name and its period (the
                                                    events counted since the event's last sample),
                                                    for a record of several events (-e a,b,...)
  device-profile.py events <samples.tsv> <dso> [<tid>]   (round 252) the event counts by part of an
                                                    extract --events table (any program: <dso> is the
                                                    basename that counts as ours; with <tid> only that
                                                    thread's samples): events_by_part()'s lines; last
      events: <dso> parts <k> samples <n>, or events: ERROR <what> (exit 1)
  device-profile.py dfuncs <lib.so> <out.txt>       a stripped library's functions from its .eh_frame,
                                                    named by its exports, else fn_<start> (the GL
                                                    driver's; dfuncs())
  device-profile.py tree <profile> <dir> <dfuncs.txt> [<min us a draw>]   the callee tree below each
                                                    call out of liboot3d.so of an app profile with
                                                    call chains (tree_app()); last line
      tree: <profile> roots <k> of <n> below <samples> samples <all>, or tree: ERROR <what> (exit 1)
  device-profile.py summary <profile> <dir>         the summary; its last line is
      profile: <profile> game <pct>% hle <pct>% kernel <pct>% other <pct>% samples <n>
  or  profile: ERROR <what>     (exit 1) when an input is missing or unreadable - never a partial summary.
  For a profile of the app's render thread (watch.txt has a `tid <n>` line, not a `pid` line; --target
  app of device-profile.sh) the summary is summary_app()'s; its last line is
      profile: <profile> app ours <pct>% driver <pct>% libc <pct>% kernel <pct>% other <pct>% samples <n>

summary reads from <dir>: samples.tsv, code-syms.txt, stat.txt (simpleperf stat -o), watch.txt (the
watcher's `pid <n>` line), <profile>-1.log (the app's logcat) and <profile>-1.guest.log (files/guest.log).
samples.tsv lines have 6 fields (no chain column) or 7.

The split by part (item 116, slice 2), printed when <dir> holds guest-funcs.txt (gsyms; written by
device-profile.sh --call-graph): every guest sample goes to one part, by walking its frames from the
PC outwards (for a kernel sample: from the first user frame, the user function that entered the
kernel by a system call, a fault or a signal's return) to the first frame that is
  game code      a PC in the guest image
  patch stubs    a PC in the stubs
  <file>         a function of our runtime (guest-funcs.txt names it runtime/...), the part is its
                 source file; capture.cpp's write-fault handler (on_sigsegv, unguard) is its own
                 part `capture.cpp write faults`
Frames of libc, libc++, [vdso] and the like are passed over, so their time goes to their caller. A
sample whose walk ends without such a frame goes to `no runtime caller: <its first user frame's
dso or libguest.so (libc)>`, a kernel sample with no user frame at all to `kernel, no user frame`
(the unattributed share). ms a VBlank = the part's share of the samples x simpleperf stat's
task-clock (the threads' CPU time) / the window's VBlanks.

Buckets (fixed rules of item 116; shares are of the samples on the guest process's threads only,
samples of any other pid are left out and counted):
  game    the PC lies in the guest image's executable range (guest.log `guest: image exec <a>+<size>`);
          named by the nearest code.elf symbol at or below it (the `sub_%08x` names romtool gave
          code.elf from the recovered blocks; symbols carry no size, so a PC past a function's real
          end counts to it)
  hle     our runtime: libguest.so (static, so its libc is in it too and counts here) and the patch
          stubs at kStubBase (runtime/guest/guest.h 0x01000000; patch.cpp's static_assert) up to
          guest.log's `stub_bytes=`
  kernel  the sample is in kernel mode ([kernel.kallsyms], kernel modules)
  other   any other named mapping ([vdso], [sigpage], ...), and every PC in no known mapping;
          the count of the latter is printed on its own line
"""
import bisect
import os
import re
import struct
import sys

STUB_BASE = 0x01000000  # runtime/guest/guest.h kStubBase (patch.cpp: static_assert == 0x01000000)
STAT_EVENTS = ("emulation-faults", "context-switches", "page-faults")
TOP = 15
NDK = os.environ.get("ANDROID_NDK") or os.path.expanduser("~/Tools/android-sdk/ndk/27.2.12479018")
NDK_NM = NDK + "/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-nm"
NDK_SYMBOLIZER = NDK_NM[:-len("llvm-nm")] + "llvm-symbolizer"
FRAME_SEP, FIELD_SEP = "\x1e", "\x1f"
FAULT_FUNCS = ("on_sigsegv(", "unguard(")  # capture.cpp: the write tracking's SIGSEGV handler


class Missing(Exception):
    pass


def syms(elf_path, out_path):
    """FUNC symbols of a 32-bit little-endian ELF (ELF spec: Elf32_Sym, st_info & 0xf == STT_FUNC 2)."""
    d = open(elf_path, "rb").read()
    if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
        raise Missing(f"{elf_path} is not a 32-bit little-endian ELF")
    shoff, = struct.unpack_from("<I", d, 32)
    shentsize, shnum = struct.unpack_from("<HH", d, 46)
    secs = [struct.unpack_from("<10I", d, shoff + i * shentsize) for i in range(shnum)]
    out = {}
    for s in secs:
        if s[1] != 2:  # SHT_SYMTAB
            continue
        strtab = secs[s[6]]
        for k in range(s[5] // 16):
            name, value, size, info = struct.unpack_from("<IIIB", d, s[4] + k * 16)
            if info & 0xF != 2:
                continue
            o = strtab[4] + name
            nm = d[o:d.index(b"\0", o)].decode("ascii", "replace")
            out[value & ~1] = nm  # bit 0 marks a Thumb function
    if not out:
        raise Missing(f"{elf_path} has no function symbols")
    with open(out_path, "w") as f:
        for a in sorted(out):
            f.write(f"0x{a:08x} {out[a]}\n")


def extract(data_path, out_path, addr=False, events=False):
    lib_dir = os.environ.get(
        "DP_SIMPLEPERF_DIR", NDK + "/simpleperf")
    sys.path.insert(0, lib_dir)
    from simpleperf_report_lib import ReportLib  # noqa: E402 (the NDK's own module)
    lib = ReportLib()
    lib.SetLogSeverity("error")
    lib.SetRecordFile(data_path)
    n = 0
    with open(out_path, "w") as f:
        while True:
            s = lib.GetNextSample()
            if s is None:
                break
            sym = lib.GetSymbolOfCurrentSample()
            clean = lambda t: re.sub(r"[\t\n\x1e\x1f]", " ", t)  # noqa: E731
            cc = lib.GetCallChainOfCurrentSample()
            chain = []
            for i in range(cc.nr):
                e = cc.entries[i]
                dso = clean(e.symbol.dso_name)
                kern = 1 if dso.startswith("[kernel") or dso.endswith(".ko") else 0
                fr = [f"{e.ip:x}", str(kern), dso, clean(e.symbol.symbol_name)]
                if addr:
                    fr.extend((f"{e.symbol.symbol_addr:x}", f"{e.symbol.vaddr_in_file:x}"))
                chain.append(FIELD_SEP.join(fr))
            f.write(f"{s.pid}\t{s.tid}\t{s.ip:x}\t{1 if s.in_kernel else 0}\t"
                    f"{clean(sym.dso_name)}\t{clean(sym.symbol_name)}\t{FRAME_SEP.join(chain)}"
                    + (f"\t{sym.symbol_addr:x}" if addr else "")
                    + (f"\t{clean(lib.GetEventOfCurrentSample().name)}\t{s.period}" if events else "")
                    + "\n")
            n += 1
    lib.Close()
    if n == 0:
        raise Missing(f"{data_path} holds no samples")


def gsyms(exe_path, out_path):
    """The guest's functions with size and source file (llvm-nm -l: the file of the debug info)."""
    import subprocess
    nm = os.environ.get("DP_NM", NDK_NM)
    p = subprocess.run([nm, "-l", "-S", "-C", "--defined-only", exe_path], capture_output=True,
                       text=True, errors="replace")
    if p.returncode != 0:
        raise Missing(f"{nm} failed on {exe_path}: {p.stderr.strip()[:200]}")
    out = {}
    for line in p.stdout.split("\n"):
        head, _, loc = line.partition("\t")
        f = head.split(" ", 3)
        if len(f) != 4 or f[2] not in ("t", "T", "w", "W"):
            continue
        a, size = int(f[0], 16) & ~1, int(f[1], 16)
        if size == 0:
            continue
        path = loc.rsplit(":", 1)[0] if loc else ""
        i = max(path.rfind("/runtime/"), path.rfind("/app/jni/"))
        src = path[i + 1:] if i >= 0 else (path if path.startswith(("runtime/", "app/jni/")) else "")
        out[a] = (size, src, f[3])
    if not out:
        raise Missing(f"{exe_path} has no sized function symbols")
    with open(out_path, "w") as fo:
        for a in sorted(out):
            size, src, name = out[a]
            fo.write(f"0x{a:08x} 0x{size:x}\t{src}\t{name}\n")


def read(path, what):
    try:
        return open(path, encoding="utf-8", errors="replace").read()
    except OSError:
        raise Missing(f"no {what} ({path})")


def summary(profile, d):
    out = []
    watch = read(os.path.join(d, "watch.txt"), "watch.txt")
    if re.search(r"^tid \d+", watch, re.M):
        return summary_app(profile, d, watch)
    m = re.search(r"^pid (\d+)", watch, re.M)
    if not m:
        raise Missing("watch.txt names no guest pid")
    pid = int(m.group(1))
    glog = read(os.path.join(d, f"{profile}-1.guest.log"), "guest.log")
    m = re.search(r"^guest: image exec 0x([0-9a-f]+)\+0x([0-9a-f]+)", glog, re.M)
    if not m:
        raise Missing("guest.log has no `guest: image exec` line")
    img_lo = int(m.group(1), 16)
    img_hi = img_lo + int(m.group(2), 16)
    m = re.search(r"^guest: patch .*\bstub_bytes=(\d+)", glog, re.M)
    if not m:
        raise Missing("guest.log has no `guest: patch ... stub_bytes=` line")
    stub_hi = STUB_BASE + int(m.group(1))
    alog = read(os.path.join(d, f"{profile}-1.log"), "the app's log")
    vb = [int(x) for x in re.findall(r"guest VBlanks [0-9.]+ a second \((\d+)\)", alog)]
    m = re.search(r"MEASURE interval 1: \d+ frames in (\d+) s after", alog)
    if not vb or not m or int(m.group(1)) <= 0:
        raise Missing("the app's log has no WINDOW VBlank counts or no `MEASURE interval 1` line")
    vb_rate = sum(vb) / int(m.group(1))
    stat = read(os.path.join(d, "stat.txt"), "stat.txt")
    counts = {}
    for ev in STAT_EVENTS:
        m = re.search(r"^\s*([0-9,]+)\s+" + re.escape(ev) + r"\b", stat, re.M)
        if not m:
            raise Missing(f"stat.txt has no {ev} count")
        counts[ev] = int(m.group(1).replace(",", ""))
    m = re.search(r"Total test time: ([0-9.]+) seconds", stat)
    if not m or float(m.group(1)) <= 0:
        raise Missing("stat.txt has no `Total test time`")
    stat_s = float(m.group(1))
    sy = read(os.path.join(d, "code-syms.txt"), "code-syms.txt").split("\n")
    sym_a, sym_n = [], []
    for line in sy:
        if line:
            a, n = line.split(" ", 1)
            sym_a.append(int(a, 16))
            sym_n.append(n)
    if not sym_a:
        raise Missing("code-syms.txt is empty")

    buckets = {"game": 0, "hle": 0, "kernel": 0, "other": 0}
    funcs = {}
    unmapped = foreign = 0
    tids = set()
    mine = []  # (tid, the frames from the PC outwards: (ip, in kernel, dso, symbol)) for the split
    for line in read(os.path.join(d, "samples.tsv"), "samples.tsv").split("\n"):
        if not line:
            continue
        f = line.split("\t")
        if len(f) not in (6, 7):
            raise Missing(f"samples.tsv has a malformed line: {line[:80]}")
        if int(f[0]) != pid:
            foreign += 1
            continue
        tids.add(f[1])
        ip = int(f[2], 16)
        dso, sym = f[4], ("" if f[5] == "unknown" else f[5])  # the report library's "no symbol"
        base = os.path.basename(dso)
        if f[3] == "1" or dso.startswith("[kernel") or dso.endswith(".ko"):
            b, name = "kernel", sym or "[kernel]"
        elif img_lo <= ip < img_hi:
            i = bisect.bisect_right(sym_a, ip) - 1
            b, name = "game", sym_n[i] if i >= 0 else "[image, before the first symbol]"
        elif STUB_BASE <= ip < stub_hi:
            b, name = "hle", "[patch stubs]"
        elif base == "libguest.so":
            b, name = "hle", sym or f"libguest.so+0x{ip:x}"
        elif dso and dso not in ("unknown", "//anon") and not dso.startswith("[anon"):
            b, name = "other", f"{base}:{sym}" if sym else base
        else:
            b, name = "other", "[no known mapping]"
            unmapped += 1
        buckets[b] += 1
        funcs[(b, name)] = funcs.get((b, name), 0) + 1
        frames = [(ip, b == "kernel", dso, sym)]
        for fr in (f[6].split(FRAME_SEP) if len(f) == 7 and f[6] else []):
            x = fr.split(FIELD_SEP)
            if len(x) != 4:
                raise Missing(f"samples.tsv has a malformed chain frame: {fr[:80]!r}")
            frames.append((int(x[0], 16), x[1] == "1", x[2], "" if x[3] == "unknown" else x[3]))
        mine.append((f[1], frames))
    total = sum(buckets.values())
    if total == 0:
        raise Missing(f"no sample of the guest's pid {pid} in samples.tsv")

    pct = lambda k: 100.0 * k / total  # noqa: E731
    out.append(f"profile: {total} samples on the guest's {len(tids)} threads (pid {pid}); "
               f"{foreign} of other pids left out")
    out.append(f"profile: the guest image 0x{img_lo:08x}-0x{img_hi:08x}, stubs "
               f"0x{STUB_BASE:08x}-0x{stub_hi:08x}")
    for b in buckets:
        out.append(f"profile: {b:6s} {pct(buckets[b]):5.1f}%  {buckets[b]} samples")
    out.append(f"profile: {unmapped} samples in no known mapping (counted as other)")
    out.append(f"profile: top {TOP} functions (share of all samples)")
    for (b, name), k in sorted(funcs.items(), key=lambda kv: (-kv[1], kv[0]))[:TOP]:
        out.append(f"profile:   {pct(k):5.1f}%  {k:7d}  {b:6s} {name}")
    vbs = vb_rate * stat_s
    out.append(f"profile: stat over {stat_s:.1f} s = {vbs:.0f} VBlanks ({vb_rate:.2f} a second "
               f"from the app's WINDOW lines)")
    for ev in STAT_EVENTS:
        out.append(f"profile: {ev} {counts[ev]} ({counts[ev] / vbs:.2f} a VBlank)")
    if os.path.exists(os.path.join(d, "guest-funcs.txt")):
        m = re.search(r"^\s*([0-9,.]+)\(ms\)\s+task-clock\b", stat, re.M)
        if not m:
            raise Missing("stat.txt has no task-clock (the split's ms)")
        task_ms = float(m.group(1).replace(",", ""))
        out.extend(split(mine, os.path.join(d, "guest-funcs.txt"), (img_lo, img_hi), stub_hi,
                         task_ms / vbs))
    out.append(f"profile: {profile} " + " ".join(f"{b} {pct(buckets[b]):.1f}%" for b in buckets)
               + f" samples {total}")
    return out


# Round 166 (ROADMAP item 107, D37): the app's render thread. Parts by the dso of the leaf frame.
APP_DSO = "liboot3d.so"
DRIVER_RE = re.compile(r"mali|GLES|EGL|libgsl|vulkan|libhardware|gralloc|libui|libnativewindow", re.I)
LIBC_RE = re.compile(r"^(libc|libm|libdl|ld-android|liblog|libbase)\b|^libc\+\+")
APP_PARTS = ("ours", "driver", "libc", "kernel", "other")
TOPN = 10
# Round 252 (ROADMAP item 151, S35): a record of several events (device-profile.sh --events). Each
# sample of an event carries its period, the events counted since that event's previous sample on
# the thread, so the sum of the periods of the samples whose leaf lies in a part estimates the
# event's count in that part (simpleperf's own `report --sort dso` "Event count"). cpu-cycles and
# instructions give the part's IPC; every other event is printed per 1000 instructions of the part.
# ASSUMPTION: a sample's leaf is where its event was counted; flips if the PMU's skid moves the
# overflow's IP by more than a few instructions past a part's boundary (a call into the driver).
EVENTS_NEEDED = ("cpu-cycles", "instructions")


def dso_part_of(dso, ours):
    """dso_part() with another program's basename as ours (the events subcommand: the bench)."""
    b = os.path.basename(dso)
    if b == ours:
        return "ours"
    return "other" if b == APP_DSO else dso_part(dso)


def events_by_part(rows, ours=APP_DSO):
    """rows: (in kernel, dso, event, period) of every sample of the thread. Returns the lines: per
    part (and `all`) the cycles, instructions, IPC and each other event's count and count per 1000
    instructions; the events in the order they first appear."""
    sums, order = {}, []
    for kern, dso, ev, period in rows:
        p = "kernel" if kern else dso_part_of(dso, ours)
        if ev not in order:
            order.append(ev)
        for q in (p, "all"):
            c = sums.setdefault(q, {})
            c[ev] = c.get(ev, 0) + period
    missing = [e for e in EVENTS_NEEDED if e not in order]
    if missing:
        raise Missing(f"no samples of {', '.join(missing)} (the events' IPC needs both)")
    out = [f"profile: events by part (sums of the samples' periods; IPC = instructions / cpu-cycles, "
           f"others per 1000 instructions): {', '.join(order)}"]
    for p in APP_PARTS + ("all",):
        c = sums.get(p)
        if not c:
            continue
        cyc, ins = c.get("cpu-cycles", 0), c.get("instructions", 0)
        ipc = f"{ins / cyc:.3f}" if cyc else "-"
        line = f"profile: events {p:6s} cycles {cyc} instructions {ins} IPC {ipc}"
        for ev in order:
            if ev in EVENTS_NEEDED:
                continue
            k = c.get(ev, 0)
            line += f"  {ev} {k} ({1000.0 * k / ins:.2f}/1k)" if ins else f"  {ev} {k} (-/1k)"
        out.append(line)
    return out


def events_table(path, ours, tid=None):
    """The events subcommand: events_by_part() of an extract --addr --events table."""
    rows = []
    for line in read(path, "samples.tsv").split("\n"):
        if not line:
            continue
        f = line.split("\t")
        if len(f) != 10:
            raise Missing(f"samples.tsv has a line without the event columns (extract --addr --events): "
                          f"{line[:80]}")
        if tid is not None and f[1] != tid:
            continue
        rows.append((f[3] == "1", f[4], f[8], int(f[9])))
    if not rows:
        raise Missing("no sample" + (f" of thread {tid}" if tid else "") + f" in {path}")
    parts = {("kernel" if k else dso_part_of(d, ours)) for k, d, _, _ in rows}
    return events_by_part(rows, ours) + [f"events: {ours} parts {len(parts)} samples {len(rows)}"]


def dso_part(dso):
    b = os.path.basename(dso)
    if b == APP_DSO:
        return "ours"
    if DRIVER_RE.search(b):
        return "driver"
    if LIBC_RE.search(b):
        return "libc"
    return "other"


def call_sites(lib, vaddrs):
    """`file:line` of the call each address (the return address in the file, hex int) belongs to,
    by the NDK's llvm-symbolizer (DP_SYMBOLIZER) on the unstripped library: the line of address-1,
    the innermost inlined frame."""
    import subprocess
    tool = os.environ.get("DP_SYMBOLIZER", NDK_SYMBOLIZER)
    p = subprocess.run([tool, f"--obj={lib}", "--functions=none", "--basenames"]
                       + [f"0x{max(v - 1, 0):x}" for v in vaddrs], capture_output=True, text=True,
                       errors="replace")
    blocks = p.stdout.split("\n\n")
    if p.returncode != 0 or len(blocks) < len(vaddrs):
        raise Missing(f"{tool} failed on {lib}: {p.stderr.strip()[:200] or 'too few answers'}")
    out = {}
    for v, b in zip(vaddrs, blocks):
        first = b.strip().split("\n")[0] if b.strip() else ""
        m = re.match(r"(.*):(\d+):\d+$", first)
        out[v] = f"{m.group(1)}:{m.group(2)}" if m and m.group(1) != "??" else "(no line)"
    return out


def load_app(profile, d, watch):
    """The window of an app profile (summary_app's inputs, read and checked): the render thread's
    tid, the shown frames and the window's seconds of `MEASURE interval 1`, the draws a frame and
    the draw and gl ms of the stages line, the thread's task-clock ms, and its samples - each a
    list of frames, leaf first, (ip, in kernel, dso, symbol, function address, address in the file;
    0 for the leaf, whose file address the extraction does not give)."""
    m = re.search(r"^tid (\d+)", watch, re.M)
    tid = m.group(1)
    alog = read(os.path.join(d, f"{profile}-1.log"), "the app's log")
    m = re.search(r"MEASURE interval 1: (\d+) frames in (\d+) s after", alog)
    if not m or int(m.group(1)) <= 0:
        raise Missing("the app's log has no `MEASURE interval 1` line")
    frames, win_s = int(m.group(1)), int(m.group(2))
    m = re.search(r"MEASURE stages, profile \d+, mean ms per frame over (\d+) frames: .*?"
                  r" draw ([0-9.]+) \(arrays [0-9.]+ config [0-9.]+ gl ([0-9.]+) rest [0-9.]+, "
                  r"([0-9.]+) draws\)", alog)
    # the stages line's means are over the frames the app read (worked) in the window, which are
    # not its shown frames (two read frames a shown one in a hit): the window's draws are its draws
    # a read frame times its read frames
    draws = float(m.group(4)) if m else 0.0
    wdraws = draws * int(m.group(1)) if m else 0.0
    draw_ms, gl_ms = (float(m.group(2)), float(m.group(3))) if m else (0.0, 0.0)
    stat = read(os.path.join(d, "stat.txt"), "stat.txt")
    m = re.search(r"^\s*([0-9,.]+)\(ms\)\s+task-clock\b", stat, re.M)
    if not m:
        raise Missing("stat.txt has no task-clock")
    task_ms = float(m.group(1).replace(",", ""))
    # cpu-cycles and instructions (the watcher counts them since S33; older stat.txt files lack them)
    counts = {}
    for ev in ("cpu-cycles", "instructions"):
        m = re.search(r"^\s*([0-9,]+)\s+" + re.escape(ev) + r"\b", stat, re.M)
        counts[ev] = int(m.group(1).replace(",", "")) if m else None
    fa, fe, fsrc = [], [], []
    for line in read(os.path.join(d, "app-funcs.txt"), "app-funcs.txt").split("\n"):
        if line:
            head, src, _ = line.split("\t", 2)
            a, size = head.split(" ")
            fa.append(int(a, 16))
            fe.append(int(a, 16) + int(size, 16))
            fsrc.append(os.path.basename(src) if src else "")
    if not fa:
        raise Missing("app-funcs.txt is empty")

    def source(addr):
        i = bisect.bisect_right(fa, addr) - 1
        if i >= 0 and addr < fe[i]:
            return fsrc[i] or "(no source: static libc++ or generated)"
        return "(no symbol)"

    samples, foreign, chains, ev_rows = [], 0, 0, []
    cols = None
    for line in read(os.path.join(d, "samples.tsv"), "samples.tsv").split("\n"):
        if not line:
            continue
        f = line.split("\t")
        if len(f) not in (8, 10):
            raise Missing(f"samples.tsv has a line without the function addresses (extract --addr): "
                          f"{line[:80]}")
        if cols is None:
            cols = len(f)
        elif len(f) != cols:
            raise Missing("samples.tsv mixes lines with and without the event columns")
        if f[1] != tid:
            foreign += 1
            continue
        if cols == 10:
            # a record of several events: every event goes to the table by part, only the
            # cpu-cycles samples to the time split (as a record of cpu-cycles alone)
            ev_rows.append((f[3] == "1", f[4], f[8], int(f[9])))
            if f[8] != "cpu-cycles":
                continue
        fr = [(int(f[2], 16), f[3] == "1", f[4], "" if f[5] == "unknown" else f[5], int(f[7], 16), 0)]
        for x in (f[6].split(FRAME_SEP) if f[6] else []):
            y = x.split(FIELD_SEP)
            if len(y) != 6:
                raise Missing(f"samples.tsv has a malformed chain frame: {x[:80]!r}")
            fr.append((int(y[0], 16), y[1] == "1", y[2], "" if y[3] == "unknown" else y[3], int(y[4], 16),
                       int(y[5], 16)))
        chains += 1 if len(fr) > 1 else 0
        samples.append(fr)
    n = len(samples)
    if n == 0:
        raise Missing(f"no sample of the render thread (tid {tid}) in samples.tsv"
                      + (" of cpu-cycles" if ev_rows else ""))
    events = events_by_part(ev_rows) if ev_rows else []
    return dict(events=events, tid=tid, frames=frames, win_s=win_s, draws=draws, wdraws=wdraws, draw_ms=draw_ms, gl_ms=gl_ms,
                task_ms=task_ms, cycles=counts["cpu-cycles"], instructions=counts["instructions"],
                samples=samples, foreign=foreign, chains=chains, source=source)


TREE_MIN_US = 3.0
TREE_FLAT = 30


def dfuncs(lib_path, out_path):
    """The functions of a stripped library (the GL driver): one per FDE of its .eh_frame (the NDK's
    llvm-dwarfdump --eh-frame, or DP_DWARFDUMP), "0x%x 0x%x\t<name>" sorted by start, <name> the
    exported function (.dynsym: llvm-nm -D --defined-only, or DP_NM) that starts in it (several: joined
    by '/'), else fn_<start in hex>. The first line is `# <the library's file name>`: the frames of
    that file are the ones `tree` names by it."""
    import subprocess
    dump = os.environ.get("DP_DWARFDUMP", NDK_NM[:-len("llvm-nm")] + "llvm-dwarfdump")
    p = subprocess.run([dump, "--eh-frame", lib_path], capture_output=True, text=True, errors="replace")
    if p.returncode != 0:
        raise Missing(f"{dump} failed on {lib_path}: {p.stderr.strip()[:200]}")
    ranges = {}
    for m in re.finditer(r"\bFDE cie=[0-9a-f]+ pc=([0-9a-f]+)\.\.\.([0-9a-f]+)", p.stdout):
        lo, hi = int(m.group(1), 16), int(m.group(2), 16)
        if hi > lo:
            ranges[lo] = max(hi, ranges.get(lo, 0))
    if not ranges:
        raise Missing(f"{lib_path} has no FDE in .eh_frame")
    nm = os.environ.get("DP_NM", NDK_NM)
    p = subprocess.run([nm, "-D", "--defined-only", lib_path], capture_output=True, text=True,
                       errors="replace")
    if p.returncode != 0:
        raise Missing(f"{nm} failed on {lib_path}: {p.stderr.strip()[:200]}")
    exp = {}
    for line in p.stdout.split("\n"):
        f = line.split()
        if len(f) == 3 and f[1] in "Tt" and len(f[1]) == 1:
            exp.setdefault(int(f[0], 16), set()).add(f[2])
    los = sorted(ranges)
    named = {}
    for a, names in exp.items():
        i = bisect.bisect_right(los, a) - 1
        if i >= 0 and a < ranges[los[i]]:
            named.setdefault(los[i], set()).update(names)
    with open(out_path, "w") as f:
        f.write(f"# {os.path.basename(lib_path)}\n")
        for lo in los:
            nmv = "/".join(sorted(named[lo])) if lo in named else f"fn_{lo:x}"
            f.write(f"0x{lo:x} 0x{ranges[lo] - lo:x}\t{nmv}\n")


def tree_app(profile, d, funcs_path, min_us=TREE_MIN_US):
    """The callee tree below each call out of liboot3d.so, from an app profile with call chains
    (<dir> as summary_app reads it, plus dfuncs' table of the driver). A sample whose chain holds a
    frame of ours (the innermost one) and frames below it is given to that frame's call site
    (file:line of app-lib.txt's library, as summary_app's call sites), and along the frames below,
    outermost first, to one node each: a function of the table's library by its name (the frame's
    address in the file: a chain frame's own, the leaf's its ip less the library's load bias, read
    from any chain frame of the library), a kernel frame `[kernel] <symbol>`, any other
    `<file>:<symbol>`. Per node: share of all the thread's samples, us a draw (as summary_app),
    self (samples whose leaf it is); children under <min_us> a draw are left out. Then per root
    over <min_us>, the functions by inclusive time (a function counted once a sample) and the
    kernel and libc time below it."""
    watch = read(os.path.join(d, "watch.txt"), "watch.txt")
    if not re.search(r"^tid \d+", watch, re.M):
        raise Missing("watch.txt names no render tid (tree needs an app profile)")
    w = load_app(profile, d, watch)
    samples = w["samples"]
    n = len(samples)
    lines = read(funcs_path, "the driver's function table").split("\n")
    if not lines or not lines[0].startswith("# "):
        raise Missing(f"{funcs_path} has no `# <library>` first line (dfuncs)")
    flib = lines[0][2:].strip()
    fa, fe, fn = [], [], []
    for line in lines[1:]:
        if line:
            head, name = line.split("\t", 1)
            a, size = head.split(" ")
            fa.append(int(a, 16))
            fe.append(int(a, 16) + int(size, 16))
            fn.append(name)
    if not fa:
        raise Missing(f"{funcs_path} lists no function")
    bias = {}
    for fr in samples:
        for x in fr[1:]:
            if not x[1] and x[5]:
                bias.setdefault(x[2], x[0] - x[5])

    def name(x, leaf):
        b = os.path.basename(x[2]) or "?"
        if x[1]:
            return f"[kernel] {x[3] or hex(x[0])}"
        if b == flib:
            va = x[0] - bias[x[2]] if leaf and x[2] in bias else (x[5] if not leaf else None)
            if va is None:
                return f"{b}:(no bias)"
            i = bisect.bisect_right(fa, va) - 1
            return fn[i] if i >= 0 and va < fe[i] else f"{b}+0x{va:x}"
        return f"{b}:{x[3] or hex(x[0])}"

    per_frame = w["task_ms"] / w["frames"]
    pc = lambda k: 100.0 * k / n  # noqa: E731
    us = lambda k: (1000.0 * w["task_ms"] * k / n / w["wdraws"]) if w["wdraws"] > 0 else float("nan")  # noqa: E731
    roots = {}  # call-site vaddr -> node; node = [count, self, children]
    flat = {}
    below = 0
    for fr in samples:
        i = next((j for j, x in enumerate(fr) if not x[1] and os.path.basename(x[2]) == APP_DSO), None)
        if not i:
            continue
        below += 1
        node = roots.setdefault(fr[i][5], [0, 0, {}])
        node[0] += 1
        seen = set()
        fl = flat.setdefault(fr[i][5], {})
        for j in range(i - 1, -1, -1):
            nm = name(fr[j], j == 0)
            node = node[2].setdefault(nm, [0, 0, {}])
            node[0] += 1
            if j == 0:
                node[1] += 1
            if nm not in seen:
                seen.add(nm)
                fl[nm] = fl.get(nm, 0) + 1
    lib = read(os.path.join(d, "app-lib.txt"), "app-lib.txt").strip()
    sites = call_sites(lib, sorted(roots))
    out = [f"tree: {below} of {n} samples below a call out of liboot3d.so; per node: share of all samples, "
           f"us a draw ({w['wdraws']:.0f} draws in the window, {w['frames']} frames shown), self share; "
           f"children under {min_us:g} us a draw left out"]

    def walk(nm, node, depth):
        out.append(f"tree: {'  ' * depth}{pc(node[0]):5.1f}% {us(node[0]):7.1f} us  self {pc(node[1]):4.1f}%  {nm}")
        for c, cn in sorted(node[2].items(), key=lambda kv: (-kv[1][0], kv[0])):
            if us(cn[0]) >= min_us:
                walk(c, cn, depth + 1)

    big = []
    for va, node in sorted(roots.items(), key=lambda kv: (-kv[1][0], sites[kv[0]])):
        if us(node[0]) < min_us:
            continue
        big.append(va)
        walk(f"call site {sites[va]}", node, 0)
    for va in big:
        out.append(f"tree: below call site {sites[va]}, functions by inclusive time (top {TREE_FLAT})")
        for nm, k in sorted(flat[va].items(), key=lambda kv: (-kv[1], kv[0]))[:TREE_FLAT]:
            out.append(f"tree:   {pc(k):5.1f}% {us(k):7.1f} us  {nm}")
    out.append(f"tree: {profile} roots {len(big)} of {len(roots)} below {below} samples {n}")
    return out


def summary_app(profile, d, watch):
    """The profile of the app's render thread (simpleperf record -t <tid>), from <dir>: watch.txt
    (`tid <n>`), samples.tsv (device-profile.py extract --addr), app-funcs.txt (gsyms of the
    unstripped liboot3d.so), stat.txt (task-clock of the thread; cpu-cycles and instructions, when
    counted, give its GHz and IPC), <profile>-1.log (the app's log:
    `MEASURE interval 1: <n> frames`, `MEASURE stages ... (<d> draws`).
    Every sample is one leaf part: ours (liboot3d.so: runtime/pica ... by source file and function),
    driver (libGLES_mali, libmali, the EGL/GLES loader), libc, kernel, other. A sample of the
    driver, libc or kernel is also given to the nearest frame of liboot3d.so in its chain (empty
    without a call graph): the function of ours that called it, so the driver's time is read by
    its caller. A kernel sample with no user frame is counted apart. ms a frame = the part's share
    x the thread's task-clock / the frames of `MEASURE interval 1`; us a draw = the share x the
    task-clock / the window's draws (the stages line's draws a frame x the frames it is a mean over:
    the frames the app read, not the ones it showed)."""
    w = load_app(profile, d, watch)
    tid, frames, win_s, draws, wdraws, draw_ms, gl_ms, task_ms = (w[k] for k in (
        "tid", "frames", "win_s", "draws", "wdraws", "draw_ms", "gl_ms", "task_ms"))
    samples, foreign, chains, source = w["samples"], w["foreign"], w["chains"], w["source"]
    n = len(samples)

    def label(fr):
        return fr[3] or f"0x{fr[0]:x}"

    parts = dict.fromkeys(APP_PARTS, 0)
    leaves, ours_src, ours_fn, callers, kern_by, no_user, driver_leaf = {}, {}, {}, {}, {}, 0, {}
    entries, site_hits = {}, {}
    for fr in samples:
        top = fr[0]
        p = "kernel" if top[1] else dso_part(top[2])
        parts[p] += 1
        lf = (p, f"{os.path.basename(top[2]) or '?'}:{label(top)}")
        leaves[lf] = leaves.get(lf, 0) + 1
        if p == "ours":
            sf = source(top[4])
            ours_src[sf] = ours_src.get(sf, 0) + 1
            ours_fn[(sf, label(top))] = ours_fn.get((sf, label(top)), 0) + 1
        if p == "driver":
            driver_leaf[label(top)] = driver_leaf.get(label(top), 0) + 1
        # the nearest function of ours on the chain; for a kernel sample also its first user frame
        own = next((x for x in fr if not x[1] and os.path.basename(x[2]) == APP_DSO), None)
        if p == "kernel":
            u = next((x for x in fr if not x[1]), None)
            if u is None:
                no_user += 1
                k = "(no user frame)"
            else:
                k = f"{dso_part(u[2])}: {os.path.basename(u[2])}:{label(u)}"
            kern_by[k] = kern_by.get(k, 0) + 1
        if p != "ours" and own is not None:
            site_hits.setdefault(own[5], dict.fromkeys(APP_PARTS, 0))[p] += 1
        if p != "ours" and own is not None and fr.index(own) > 0:
            callee = fr[fr.index(own) - 1]  # what our function called: the entry into the other part
            ek = f"{os.path.basename(callee[2]) or '?'}:{label(callee)}"
            entries[ek] = entries.get(ek, 0) + 1
        if p != "ours":
            key = (source(own[4]) + ": " + label(own)) if own else "(no frame of ours on the chain)"
            c = callers.setdefault(key, dict.fromkeys(APP_PARTS, 0))
            c[p] += 1
    pc = lambda k: 100.0 * k / n  # noqa: E731
    per_frame = task_ms / frames  # ms of the thread's CPU a shown frame
    ms = lambda k: per_frame * k / n  # noqa: E731
    us_draw = lambda k: (1000.0 * task_ms * k / n / wdraws) if wdraws > 0 else float("nan")  # noqa: E731
    out = [f"profile: {n} samples on the render thread (tid {tid}), {foreign} of other threads left out, "
           f"{chains} with a call chain"]
    out.append(f"profile: task-clock {task_ms:.0f} ms over a {win_s} s window, {frames} frames shown: "
               f"{per_frame:.2f} ms CPU a frame; draws a frame {draws:.1f}, {wdraws:.0f} in the window (the app's stages: draw "
               f"{draw_ms:.3f} ms, of it gl {gl_ms:.3f} ms a frame)")
    cyc, ins = w["cycles"], w["instructions"]
    if cyc and ins is not None and task_ms > 0:
        out.append(f"profile: the thread's clock {cyc / task_ms / 1e6:.2f} GHz (cpu-cycles / task-clock), IPC "
                   f"{ins / cyc:.2f} (instructions / cpu-cycles)")
    else:
        out.append("profile: the thread's clock and IPC unknown (no cpu-cycles and instructions in stat.txt)")
    for p in APP_PARTS:
        out.append(f"profile: {p:6s} {pc(parts[p]):5.1f}%  {parts[p]:7d} samples  {ms(parts[p]):6.3f} ms a frame"
                   f"  {us_draw(parts[p]):6.1f} us a draw")
    out.append(f"profile: top {TOPN} leaf functions (share of all samples, ms a frame, us a draw)")
    for (p, name), k in sorted(leaves.items(), key=lambda kv: (-kv[1], kv[0]))[:TOPN]:
        out.append(f"profile:   {pc(k):5.1f}%  {ms(k):6.3f} ms  {us_draw(k):6.1f} us  {p:6s} {name}")
    out.append("profile: ours by source file")
    for sf, k in sorted(ours_src.items(), key=lambda kv: (-kv[1], kv[0]))[:TOPN]:
        out.append(f"profile:   {pc(k):5.1f}%  {ms(k):6.3f} ms  {sf}")
    out.append(f"profile: ours, top {TOPN} functions (self)")
    for (sf, name), k in sorted(ours_fn.items(), key=lambda kv: (-kv[1], kv[0]))[:TOPN]:
        out.append(f"profile:   {pc(k):5.1f}%  {ms(k):6.3f} ms  {sf}: {name}")
    out.append(f"profile: driver, libc, kernel and other time by the function of ours that called it "
               f"(top {TOPN}; share of all samples)")
    for key, c in sorted(callers.items(), key=lambda kv: (-sum(kv[1].values()), kv[0]))[:TOPN]:
        tot = sum(c.values())
        out.append(f"profile:   {pc(tot):5.1f}%  {ms(tot):6.3f} ms  {key}  [driver {pc(c['driver']):.1f} "
                   f"libc {pc(c['libc']):.1f} kernel {pc(c['kernel']):.1f} other {pc(c['other']):.1f}]")
    lib = os.path.join(d, "app-lib.txt")
    if os.path.exists(lib) and site_hits:
        sites = call_sites(read(lib, "app-lib.txt").strip(), sorted(site_hits))
        by_site = {}
        for va, c in site_hits.items():
            sc = by_site.setdefault(sites[va], dict.fromkeys(APP_PARTS, 0))
            for q in APP_PARTS:
                sc[q] += c[q]
        out.append(f"profile: time below each call site in liboot3d.so (inclusive: what the call "
                   f"ran in the driver, libc, the kernel and elsewhere; top {2 * TOPN})")
        for key, c in sorted(by_site.items(), key=lambda kv: (-sum(kv[1].values()), kv[0]))[:2 * TOPN]:
            tot = sum(c.values())
            out.append(f"profile:   {pc(tot):5.1f}%  {ms(tot):6.3f} ms  {us_draw(tot):6.1f} us  {key}  "
                       f"[driver {pc(c['driver']):.1f} libc {pc(c['libc']):.1f} "
                       f"kernel {pc(c['kernel']):.1f} other {pc(c['other']):.1f}]")
    out.append(f"profile: time below each call out of liboot3d.so (inclusive; the callee our function "
               f"called, top {TOPN})")
    for key, k in sorted(entries.items(), key=lambda kv: (-kv[1], kv[0]))[:TOPN]:
        out.append(f"profile:   {pc(k):5.1f}%  {ms(k):6.3f} ms  {us_draw(k):6.1f} us  {key}")
    out.append(f"profile: driver, top {TOPN} leaf functions")
    for name, k in sorted(driver_leaf.items(), key=lambda kv: (-kv[1], kv[0]))[:TOPN]:
        out.append(f"profile:   {pc(k):5.1f}%  {name}")
    out.append(f"profile: kernel samples by the user function that entered the kernel "
               f"({no_user} with no user frame)")
    for key, k in sorted(kern_by.items(), key=lambda kv: (-kv[1], kv[0]))[:TOPN]:
        out.append(f"profile:   {pc(k):5.1f}%  {key}")
    out.extend(w["events"])
    out.append(f"profile: {profile} app " + " ".join(f"{p} {pc(parts[p]):.1f}%" for p in APP_PARTS)
               + f" samples {n}")
    return out


def split(mine, funcs_path, img, stub_hi, cpu_ms):
    """The split by part (the module's doc); cpu_ms: the guest threads' CPU time a VBlank."""
    fa, fe, fsrc, fname = [], [], [], []
    for line in read(funcs_path, "guest-funcs.txt").split("\n"):
        if line:
            head, src, name = line.split("\t", 2)
            a, size = head.split(" ")
            fa.append(int(a, 16))
            fe.append(int(a, 16) + int(size, 16))
            fsrc.append(src)
            fname.append(name)
    if not fa:
        raise Missing("guest-funcs.txt is empty")

    def part_of(frames):
        for ip, _, dso, _ in frames:
            if img[0] <= ip < img[1]:
                return "game code"
            if STUB_BASE <= ip < stub_hi:
                return "patch stubs"
            if os.path.basename(dso) == "libguest.so":
                i = bisect.bisect_right(fa, ip) - 1
                if i >= 0 and ip < fe[i] and fsrc[i]:
                    base = os.path.basename(fsrc[i])
                    if base == "capture.cpp" and any(k in fname[i] for k in FAULT_FUNCS):
                        return "capture.cpp write faults"
                    return base
        dso = os.path.basename(frames[0][2])
        return "no runtime caller: " + ("libguest.so (libc)" if dso == "libguest.so" else dso or "unknown")

    parts, by_tid, leaves, paths = {}, {}, {}, {}
    no_user = kern_all = 0
    for tid, frames in mine:
        k = 0
        if frames[0][1]:
            kern_all += 1
            k = 1
            u = next((i for i, fr in enumerate(frames) if not fr[1]), None)
            if u is None:
                p = "kernel, no user frame"
                no_user += 1
            else:
                p = part_of(frames[u:])
                # the kernel's own path: its outermost two frames below the arm64 entry code
                # (el0*, do_el0*, el0_svc_common, invoke_syscall): the system call or the fault
                kf = [fr[3] or "?" for fr in reversed(frames[:u])]
                i = 0
                while i < len(kf) - 1 and (kf[i].startswith(("el0", "do_el0"))
                                           or kf[i] == "invoke_syscall"):
                    i += 1
                kk = " > ".join(kf[i:i + 2])
                paths[(p, kk)] = paths.get((p, kk), 0) + 1
        else:
            p = part_of(frames)
        c = parts.setdefault(p, [0, 0])
        c[k] += 1
        t = by_tid.setdefault(tid, {})
        t[p] = t.get(p, 0) + 1
        leaf = (p, frames[0][3] or os.path.basename(frames[0][2]) or f"0x{frames[0][0]:x}")
        leaves[leaf] = leaves.get(leaf, 0) + 1
    n = len(mine)
    ms = lambda k: cpu_ms * k / n  # noqa: E731
    pc = lambda k: 100.0 * k / n  # noqa: E731
    out = [f"profile: split by part (call chains): {n} samples, the threads' CPU time {cpu_ms:.2f} ms "
           f"a VBlank (task-clock)"]
    order = sorted(parts.items(), key=lambda kv: (-sum(kv[1]), kv[0]))
    for p, (u, k) in order:
        out.append(f"profile: part {pc(u + k):5.1f}% {ms(u + k):6.2f} ms  user {u:7d} kernel {k:7d}  {p}")
        top = sorted(((lf, c) for (pp, lf), c in leaves.items() if pp == p),
                     key=lambda x: (-x[1], x[0]))[:3]
        out.append("profile:      leaves: " + "; ".join(f"{lf} {pc(c):.1f}%" for lf, c in top))
        kp = sorted(((kk, c) for (pp, kk), c in paths.items() if pp == p), key=lambda x: (-x[1], x[0]))[:4]
        if kp:
            out.append("profile:      kernel paths: " + "; ".join(f"{kk} {pc(c):.1f}%" for kk, c in kp))
    out.append(f"profile: kernel samples with no user frame (unattributed): {no_user} of {kern_all} "
               f"kernel samples, {pc(no_user):.1f}% of all")
    for tid, t in sorted(by_tid.items(), key=lambda kv: (-sum(kv[1].values()), kv[0])):
        k = sum(t.values())
        top = sorted(t.items(), key=lambda x: (-x[1], x[0]))[:3]
        out.append(f"profile: thread {tid} {pc(k):5.1f}% {ms(k):6.2f} ms: "
                   + "; ".join(f"{p} {pc(c):.1f}%" for p, c in top))
    top3 = [p for p, _ in order if p != "kernel, no user frame"][:3]
    out.append("profile: split top 3: " + "; ".join(
        f"{p} {ms(sum(parts[p])):.2f} ms {pc(sum(parts[p])):.1f}%" for p in top3))
    return out


def main(argv):
    if len(argv) in (5, 6) and argv[1] == "tree":
        try:
            mu = float(argv[5]) if len(argv) == 6 else TREE_MIN_US
            print("\n".join(tree_app(argv[2], argv[3], argv[4], mu)))
        except (Missing, ValueError, KeyError) as e:
            print(f"tree: ERROR {e}")
            return 1
        return 0
    if len(argv) in (4, 5) and argv[1] == "events":
        try:
            print("\n".join(events_table(argv[2], argv[3], argv[4] if len(argv) == 5 else None)))
        except (Missing, ValueError) as e:
            print(f"events: ERROR {e}")
            return 1
        return 0
    flags = argv[4:] if len(argv) > 4 and argv[1] == "extract" else []
    if flags in (["--addr"], ["--addr", "--events"]):
        argv = argv[:4]
    addr, events = "--addr" in flags, "--events" in flags
    if len(argv) != 4 or argv[1] not in ("syms", "extract", "gsyms", "summary", "dfuncs"):
        print(__doc__.strip().split("\n\n")[1], file=sys.stderr)
        return 2
    try:
        if argv[1] == "syms":
            syms(argv[2], argv[3])
        elif argv[1] == "extract":
            extract(argv[2], argv[3], addr, events)
        elif argv[1] == "gsyms":
            gsyms(argv[2], argv[3])
        elif argv[1] == "dfuncs":
            dfuncs(argv[2], argv[3])
        else:
            print("\n".join(summary(argv[2], argv[3])))
    except (Missing, ValueError) as e:
        if argv[1] != "summary":
            print(f"device-profile: {e}", file=sys.stderr)
            return 1
        print(f"profile: ERROR {e}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
