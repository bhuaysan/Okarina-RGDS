#!/usr/bin/env python3
"""The game's SVC and IPC call sites against what we implement (ROADMAP item 132, sweep b).

  python3 tools/stop-sweep.py static <code.elf> [--root <dir>]
  python3 tools/stop-sweep.py static --objdump-text <file> [--root <dir>]

Disassembles the ELF with `llvm-objdump -d --triple=armv6k` (or reads that text from a file, for
the tests), finds the sites, and diffs them against the implemented side read by
tools/stop-inventory.py from the tree at --root (default .). Prints TSV, then one summary line:

  gap      svc  0xNN        <Name|?>  <n sites>  <first site>  the game issues it; the inventory has
                                                               it as todo or not at all
  unused   svc  0xNN        <Name>                             todo here, no site in the game
  gap      ipc  0xHHHHHHHH  <n sites>  <first site>            a header the game builds that no
                                                               service of ours handles
  known    ipc  0xHHHHHHHH  <n sites>  <first site>            a header some service of ours handles
  summary  svc <game> <gap> <unused> dropped <k>  ipc <game> <gap> heuristic

SVC sites: every unconditional `svc #imm`. SVC numbers are 0x01-0xFF (3dbrew SVC table,
"docs/reference/SVC - 3dbrew.html"); a larger immediate is a data word decoded as code and is
dropped (counted as `dropped`). Conditional forms (`svceq`, ...) are not counted: in the game they
decode from data words.

IPC headers are a HEURISTIC, the output a list, not a proof. The command buffer is the thread-local
storage (`mrc p15, 0, rX, c13, c0, 3`) plus 0x80, its first word the header ("docs/reference/
IPC - 3dbrew.html", "docs/reference/Thread Local Storage - 3dbrew.html"). Within one function
(from its `<name>:` label to the next), in
straight-line order and ignoring branches, a register is tracked as TLS (the mrc), as the command
buffer (`add rZ, <TLS>, #0x80`) or as a constant (`mov rY, #imm`, a `movw`/`movt` pair, or an
`ldr rY, [pc, #..]` literal whose word objdump shows at its address); any other write to a register
forgets it, a `bl`/`blx` forgets r0-r3, r12 and lr. A header site is `str rY, [<TLS>, #0x80]` or
`str rY, [<command buffer>]` / `[.., #0]` with rY a constant. Which service a header goes to is
decided at run time, so a header counts as known if any service of the inventory handles it.
Missed: headers computed, loaded from memory, built in another function or after a branch merge.
"""
import importlib.util
import os
import re
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))

USAGE = "usage: stop-sweep.py static (<code.elf> | --objdump-text <file>) [--root <dir>]"

# `  2fa7d8: ee1d3f70     \tmrc\tp15, ...`; Thumb lines (4-hex groups) parse the same way.
LINE_RE = re.compile(r"^\s*([0-9a-f]+):\s+((?:[0-9a-f]{2,8} ?)+)\s*\t(\S+)(?:\t(.*))?$")
LABEL_RE = re.compile(r"^[0-9a-f]+ <[^>]+>:$")
REG = r"(r\d+|r1[0-2]|sb|sl|fp|ip|sp|lr)"
IMM = r"#(-?(?:0x[0-9a-f]+|\d+))"
MRC_TLS_RE = re.compile(r"^p15, #0x0, " + REG + r", c13, c0, #0x3$")
ADD_RE = re.compile(r"^" + REG + ", " + REG + ", " + IMM + "$")
MOV_RE = re.compile(r"^" + REG + ", " + IMM + "$")
LIT_RE = re.compile(r"^" + REG + r", \[pc, #-?0x[0-9a-f]+\]\s+@ 0x([0-9a-f]+)")
STR_RE = re.compile(r"^" + REG + r", \[" + REG + r"(?:, " + IMM + r")?\]$")
FIRST_REG_RE = re.compile(r"^" + REG + r"(?:,|$)")
NO_DEST = ("str", "stm", "cmp", "cmn", "tst", "teq", "push", "svc", "b", "bx", "pld", "nop")
ALIAS = {"sb": "r9", "sl": "r10", "fp": "r11", "ip": "r12"}

CMDBUF_OFFSET = 0x80   # 3dbrew IPC page: the command buffer is at TLS + 0x80
SVC_MAX = 0xFF         # 3dbrew SVC table: SVC numbers are 0x01-0xFF


def inventory_module():
    spec = importlib.util.spec_from_file_location("stop_inventory",
                                                  os.path.join(HERE, "stop-inventory.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def reg(name):
    return ALIAS.get(name, name)


def num(text):
    return int(text, 0) & 0xFFFFFFFF


def scan(lines):
    """(svc {num: [addr]}, dropped count, ipc {header: [addr]}) from objdump text."""
    words = {}
    parsed = []
    for line in lines:
        line = line.rstrip("\n")
        if LABEL_RE.match(line):
            parsed.append(None)
            continue
        m = LINE_RE.match(line)
        if not m:
            continue
        addr, enc, mnem, ops = int(m.group(1), 16), m.group(2).strip(), m.group(3), m.group(4) or ""
        if re.fullmatch(r"[0-9a-f]{8}", enc):
            words[addr] = int(enc, 16)
        parsed.append((addr, mnem, ops.strip()))

    svc, ipc, dropped = {}, {}, 0
    state = {}   # reg -> ("tls",) | ("cmd",) | ("const", value) | ("movw", value)
    for item in parsed:
        if item is None:   # a new function
            state = {}
            continue
        addr, mnem, ops = item
        if mnem == "svc":
            m = re.fullmatch(IMM, ops)
            if m:
                n = num(m.group(1))
                if 1 <= n <= SVC_MAX:
                    svc.setdefault(n, []).append(addr)
                else:
                    dropped += 1
            continue
        if mnem == "mrc":
            m = MRC_TLS_RE.match(ops)
            if m:
                state[reg(m.group(1))] = ("tls",)
                continue
        if mnem == "str":
            m = STR_RE.match(ops)
            if m:
                src, base = state.get(reg(m.group(1))), state.get(reg(m.group(2)))
                off = num(m.group(3)) if m.group(3) else 0
                hit = (base == ("tls",) and off == CMDBUF_OFFSET) or (base == ("cmd",) and off == 0)
                if hit and src and src[0] in ("const", "movw"):
                    ipc.setdefault(src[1], []).append(addr)
            continue
        if mnem in ("bl", "blx"):
            for r in ("r0", "r1", "r2", "r3", "r12", "lr"):
                state.pop(r, None)
            continue
        if mnem == "add":
            m = ADD_RE.match(ops)
            if m and state.get(reg(m.group(2))) == ("tls",) and num(m.group(3)) == CMDBUF_OFFSET:
                state[reg(m.group(1))] = ("cmd",)
                continue
        if mnem in ("mov", "movw"):
            m = MOV_RE.match(ops)
            if m:
                state[reg(m.group(1))] = ("movw" if mnem == "movw" else "const", num(m.group(2)))
                continue
        if mnem == "movt":
            m = MOV_RE.match(ops)
            if m:
                r, prev = reg(m.group(1)), state.get(reg(m.group(1)))
                if prev and prev[0] == "movw":
                    state[r] = ("const", (num(m.group(2)) << 16) | (prev[1] & 0xFFFF))
                else:
                    state.pop(r, None)
                continue
        if mnem == "ldr":
            m = LIT_RE.match(ops)
            if m:
                word = words.get(int(m.group(2), 16))
                if word is None:
                    state.pop(reg(m.group(1)), None)
                else:
                    state[reg(m.group(1))] = ("const", word)
                continue
        if mnem.startswith(NO_DEST):
            continue
        m = FIRST_REG_RE.match(ops)   # any other write to a register forgets it
        if m:
            state.pop(reg(m.group(1)), None)
    return svc, dropped, ipc


def disassemble(elf):
    r = subprocess.run(["llvm-objdump", "-d", "--triple=armv6k", elf],
                       capture_output=True, text=True)
    if r.returncode != 0:
        raise RuntimeError(f"llvm-objdump failed ({r.returncode}): {r.stderr.strip()[:200]}")
    return r.stdout.splitlines()


def main(argv):
    args = list(argv)
    opts = {}
    for flag in ("--root", "--objdump-text"):
        if flag in args:
            i = args.index(flag)
            if i + 1 >= len(args):
                print(USAGE, file=sys.stderr)
                return 2
            opts[flag] = args[i + 1]
            del args[i:i + 2]
    if not args or args[0] != "static" or len(args) != (1 if "--objdump-text" in opts else 2):
        print(USAGE, file=sys.stderr)
        return 2
    inv = inventory_module()
    root = opts.get("--root", ".")
    try:
        svc_rows, ipc_rows = inv.svcs(root), inv.ipcs(root)
    except inv.ParseError as e:
        print(f"stop-sweep: inventory: {e}", file=sys.stderr)
        return 1
    try:
        if "--objdump-text" in opts:
            with open(opts["--objdump-text"], encoding="utf-8", errors="replace") as f:
                lines = f.readlines()
        else:
            lines = disassemble(args[1])
    except (OSError, RuntimeError) as e:
        print(f"stop-sweep: {e}", file=sys.stderr)
        return 1

    svc_sites, dropped, ipc_sites = scan(lines)
    status = {int(n, 16): (name, st) for _, n, name, st in svc_rows}
    known = {int(h, 16) for _, _, h in ipc_rows}

    gaps = 0
    for n in sorted(svc_sites):
        name, st = status.get(n, ("?", "missing"))
        if st != "done":
            gaps += 1
            print(f"gap\tsvc\t0x{n:02X}\t{name}\t{len(svc_sites[n])}\t0x{svc_sites[n][0]:08x}")
    unused = 0
    for n in sorted(status):
        name, st = status[n]
        if st == "todo" and n not in svc_sites:
            unused += 1
            print(f"unused\tsvc\t0x{n:02X}\t{name}")
    ipc_gaps = 0
    for h in sorted(ipc_sites):
        kind = "known" if h in known else "gap"
        ipc_gaps += kind == "gap"
        print(f"{kind}\tipc\t0x{h:08X}\t{len(ipc_sites[h])}\t0x{ipc_sites[h][0]:08x}")
    print(f"summary\tsvc {len(svc_sites)} {gaps} {unused} dropped {dropped}\t"
          f"ipc {len(ipc_sites)} {ipc_gaps} heuristic")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
