#!/usr/bin/env python3
"""Round 160 (ROADMAP item 116, slice 1): the guest process's profile from tools/device-profile.sh.

  device-profile.py syms <code.elf> <out.txt>       code.elf's function symbols, "0x%08x <name>" sorted
  device-profile.py extract <perf.data> <out.tsv>   one line a sample: pid tid ip(hex) in-kernel dso symbol
                                                    (the NDK's simpleperf report library; DP_SIMPLEPERF_DIR)
  device-profile.py summary <profile> <dir>         the summary; its last line is
      profile: <profile> game <pct>% hle <pct>% kernel <pct>% other <pct>% samples <n>
  or  profile: ERROR <what>     (exit 1) when an input is missing or unreadable - never a partial summary.

summary reads from <dir>: samples.tsv, code-syms.txt, stat.txt (simpleperf stat -o), watch.txt (the
watcher's `pid <n>` line), <profile>-1.log (the app's logcat) and <profile>-1.guest.log (files/guest.log).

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


def extract(data_path, out_path):
    lib_dir = os.environ.get(
        "DP_SIMPLEPERF_DIR", "/home/ben/Tools/android-sdk/ndk/27.2.12479018/simpleperf")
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
            clean = lambda t: t.replace("\t", " ").replace("\n", " ")  # noqa: E731
            f.write(f"{s.pid}\t{s.tid}\t{s.ip:x}\t{1 if s.in_kernel else 0}\t"
                    f"{clean(sym.dso_name)}\t{clean(sym.symbol_name)}\n")
            n += 1
    lib.Close()
    if n == 0:
        raise Missing(f"{data_path} holds no samples")


def read(path, what):
    try:
        return open(path, encoding="utf-8", errors="replace").read()
    except OSError:
        raise Missing(f"no {what} ({path})")


def summary(profile, d):
    out = []
    watch = read(os.path.join(d, "watch.txt"), "watch.txt")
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
    for line in read(os.path.join(d, "samples.tsv"), "samples.tsv").split("\n"):
        if not line:
            continue
        f = line.split("\t")
        if len(f) != 6:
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
    out.append(f"profile: {profile} " + " ".join(f"{b} {pct(buckets[b]):.1f}%" for b in buckets)
               + f" samples {total}")
    return out


def main(argv):
    if len(argv) != 4 or argv[1] not in ("syms", "extract", "summary"):
        print(__doc__.strip().split("\n\n")[1], file=sys.stderr)
        return 2
    try:
        if argv[1] == "syms":
            syms(argv[2], argv[3])
        elif argv[1] == "extract":
            extract(argv[2], argv[3])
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
