#!/usr/bin/env python3
"""What the HLE and the renderer implement, read from the source text (ROADMAP item 132).

The base list the static and dynamic stop sweeps are diffed against. Source text only, no ROM.

  python3 tools/stop-inventory.py implemented [--root <dir>]

prints one TSV line per thing:

  svc          0xNN        <Name>   done|todo   runtime/hle/svc_list.inc: SVC(...) is done (a
                                                handler exists, whatever its status comment says),
                                                SVC_TODO(...) is todo
  ipc          <service>   0xHHHHHHHH           each `case 0x...:` of a `switch (cmd[0])` inside
                                                `<service>_request(` in runtime/hle/ipc_*.cpp; the
                                                service is the function name with `_` as `-`
                                                (fs_request -> fs, fs_file_request -> fs-file)
  service      <name>                           the names in kServices of runtime/hle/ipc_srv.cpp
  pica         0xNNN       <handler>            the registers make_table() in runtime/pica/pica.cpp
                                                gives a handler other than plain store
  expect-stop  <file>      <text>               the `// expect-stop:` first line of
                                                tests/guest/s_*.c

A make_table() statement the parser does not know, or a source file that is missing, ends with
exit 1 naming it: a silent skip would shrink the list. --root reads the tree at <dir> (the
tests use synthetic copies). Tested by tests/tools/stop-inventory-check.py.
"""
import glob
import os
import re
import sys

SVC_RE = re.compile(r"^SVC\((0x[0-9A-Fa-f]{2}), (\w+), \w+\)")
TODO_RE = re.compile(r"^SVC_TODO\((0x[0-9A-Fa-f]{2}), (\w+)\)")
FUNC_RE = re.compile(r"^\S.*\b(\w+)_request\(.*\{\s*$")
SWITCH_RE = re.compile(r"^\s*switch \(cmd\[0\]\) \{")
CASE_RE = re.compile(r"^\s*case (0x[0-9A-Fa-f]{8})\s*:")
SERVICE_RE = re.compile(r'^\s*\{"([^"]+)", \d+, kService\w+\},', re.M)
EXPECT_RE = re.compile(r"^// expect-stop: (.*)$")

# make_table()'s statements, one per kind.
T_STORE = re.compile(r"^for \(uint32_t id = 0; id < kNumRegs; \+\+id\) t\.h\[id\] = store;$")
T_RANGES = re.compile(r"^for \(const Range& r : (\w+)\) for \(uint32_t id = r\.first; "
                      r"id <= r\.last; \+\+id\) t\.h\[id\] = (\w+);$")
T_LOOP = re.compile(r"^for \(uint32_t id = (\w+); id <= (\w+); \+\+id\) "
                    r"(?:if \(([^)]*)\) )?t\.h\[id\] = (\w+);$")
T_ONE = re.compile(r"^((?:t\.h\[\w+\] = )+)(\w+);$")


class ParseError(Exception):
    pass


def read(root, rel):
    path = os.path.join(root, rel)
    if not os.path.isfile(path):
        raise ParseError(f"{rel}: missing")
    return open(path, encoding="utf-8").read()


def svcs(root):
    out = []
    for line in read(root, "runtime/hle/svc_list.inc").splitlines():
        m = SVC_RE.match(line)
        if m:
            out.append(("svc", m.group(1), m.group(2), "done"))
            continue
        m = TODO_RE.match(line)
        if m:
            out.append(("svc", m.group(1), m.group(2), "todo"))
    return out


def ipcs(root):
    out = []
    for path in sorted(glob.glob(os.path.join(root, "runtime/hle/ipc_*.cpp"))):
        service, in_switch = None, False
        for line in open(path, encoding="utf-8"):
            m = FUNC_RE.match(line)
            if m:
                service, in_switch = m.group(1).replace("_", "-"), False
                continue
            if line.startswith("}"):   # a top-level function ends
                service, in_switch = None, False
                continue
            if service and SWITCH_RE.match(line):
                in_switch = True
                continue
            m = CASE_RE.match(line)
            if m and in_switch:
                out.append(("ipc", service, "0x" + m.group(1)[2:].upper()))
    return out


def services(root):
    return [("service", n) for n in SERVICE_RE.findall(read(root, "runtime/hle/ipc_srv.cpp"))]


def const(txt, name):
    if re.fullmatch(r"0x[0-9A-Fa-f]+|\d+", name):
        return int(name, 0)
    m = re.search(r"constexpr uint32_t " + re.escape(name) + r" = (0x[0-9A-Fa-f]+|\d+);", txt)
    if not m:
        raise ParseError(f"pica.cpp: constant {name} not found")
    return int(m.group(1), 0)


def ranges(txt, name):
    m = re.search(r"constexpr Range " + re.escape(name) + r"\[\] = \{(.*?)\n\};", txt, re.S)
    if not m:
        raise ParseError(f"pica.cpp: range table {name} not found")
    return [(int(a, 0), int(b, 0)) for a, b in
            re.findall(r"\{(0x[0-9A-Fa-f]+), (0x[0-9A-Fa-f]+)\}", m.group(1))]


def picas(root):
    txt = read(root, "runtime/pica/pica.cpp")
    m = re.search(r"^constexpr Table make_table\(\) \{\n(.*?)\n\}", txt, re.S | re.M)
    if not m:
        raise ParseError("pica.cpp: make_table() not found")
    # One statement per `;`, joined across lines; braces-free bodies only.
    body = " ".join(line.strip() for line in m.group(1).splitlines())
    stmts, cur, depth = [], "", 0
    for ch in body:   # split at `;` outside parentheses (a for header holds two)
        cur += ch
        depth += {"(": 1, ")": -1}.get(ch, 0)
        if ch == ";" and depth == 0:
            stmts.append(cur.strip())
            cur = ""
    if cur.strip():
        raise ParseError(f"pica.cpp: make_table() ends without `;`: {cur.strip()}")
    handler = {}
    for s in stmts:
        if s in ("Table t{};", "return t;") or T_STORE.match(s):
            continue
        r = T_RANGES.match(s)
        if r:
            for a, b in ranges(txt, r.group(1)):
                for i in range(a, b + 1):
                    handler[i] = r.group(2)
            continue
        r = T_LOOP.match(s)
        if r:
            skip = set()
            if r.group(3):
                for cond in r.group(3).split("&&"):
                    c = re.fullmatch(r"\s*id != (\w+)\s*", cond)
                    if not c:
                        raise ParseError(f"pica.cpp: make_table() condition not understood: {cond.strip()}")
                    skip.add(const(txt, c.group(1)))
            for i in range(const(txt, r.group(1)), const(txt, r.group(2)) + 1):
                if i not in skip:
                    handler[i] = r.group(4)
            continue
        r = T_ONE.match(s)
        if r:
            for idx in re.findall(r"t\.h\[(\w+)\]", r.group(1)):
                handler[const(txt, idx)] = r.group(2)
            continue
        raise ParseError(f"pica.cpp: make_table() statement not understood: {s}")
    return [("pica", f"0x{i:03X}", h) for i, h in sorted(handler.items()) if h != "store"]


def expect_stops(root):
    out = []
    for path in sorted(glob.glob(os.path.join(root, "tests/guest/s_*.c"))):
        with open(path, encoding="utf-8") as f:
            m = EXPECT_RE.match(f.readline().rstrip("\n"))
        if m:
            out.append(("expect-stop", os.path.basename(path), m.group(1)))
    return out


def main(argv):
    root = "."
    args = list(argv)
    if "--root" in args:
        i = args.index("--root")
        if i + 1 >= len(args):
            print("usage: stop-inventory.py implemented [--root <dir>]", file=sys.stderr)
            return 2
        root = args[i + 1]
        del args[i:i + 2]
    if args != ["implemented"]:
        print("usage: stop-inventory.py implemented [--root <dir>]", file=sys.stderr)
        return 2
    try:
        rows = svcs(root) + ipcs(root) + services(root) + picas(root) + expect_stops(root)
    except ParseError as e:
        print(f"stop-inventory: {e}", file=sys.stderr)
        return 1
    for row in rows:
        print("\t".join(row))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
