#!/usr/bin/env python3
"""The HLE status table, generated from the code (ROADMAP D28): no hand-kept status cells.

A kernel call's status is the comment on its line in runtime/hle/svc_list.inc:

    SVC(0x01, ControlMemory, svc_control_memory)  // partial: commit and free; other actions stop
    SVC_TODO(0x20, UnmapMemoryBlock)              (no comment: the status is "todo")

A service's status is one line in the file that answers it (runtime/hle/ipc_*.cpp):

    // HLE-STATUS [fs:USER] partial: RomFS read in place; SaveData as a host directory

Statuses: stubbed (a fixed answer), partial (the main path; the rest stops by name), done.
What a handler does not do stops by name (AGENTS.md §1), so the line names only the limits.

  python3 tools/hle-status.py           print the table (Markdown)
  python3 tools/hle-status.py --check   fail if a tag is missing, doubled or malformed

The check (run by tests/docs/run.sh): every SVC() line has a status comment; every service the
service manager hands out (the name table of ipc_srv.cpp, and srv: itself) has exactly one
HLE-STATUS line; every kernel call of docs/hle-services.md's table is in svc_list.inc. HLE_DIR and
HLE_DOC override the paths, for the revert experiments.
"""
import glob
import os
import re
import sys

HLE = os.environ.get("HLE_DIR", "runtime/hle")
DOC = os.environ.get("HLE_DOC", "docs/hle-services.md")
STATUSES = ("stubbed", "partial", "done")

SVC_RE = re.compile(r"^SVC\((0x[0-9A-F]{2}), (\w+), \w+\)\s*(?://\s*(.*))?$")
TODO_RE = re.compile(r"^SVC_TODO\((0x[0-9A-F]{2}), (\w+)\)")
TAG_RE = re.compile(r"^// HLE-STATUS \[([^\]]+)\] (\w+): (\S.*)$")
STATUS_RE = re.compile(r"^(\w+)(?:: (\S.*))?$")


def svcs(bad):
    out = {}
    path = os.path.join(HLE, "svc_list.inc")
    for n, line in enumerate(open(path, encoding="utf-8"), 1):
        line = line.rstrip("\n")
        m = SVC_RE.match(line)
        if m:
            num, name, tag = m.groups()
            s = STATUS_RE.match(tag or "")
            if not s or s.group(1) not in STATUSES:
                bad.append(f"{path}:{n}: SVC {num} {name} needs `// <stubbed|partial|done>: <limits>`")
            out[num] = (name, s.group(1) if s else "?", (s.group(2) or "") if s else "", f"{path}:{n}")
            continue
        m = TODO_RE.match(line)
        if m:
            out[m.group(1)] = (m.group(2), "todo", "no handler: the process stops and names it", f"{path}:{n}")
    return out


def services(bad):
    out = {}
    for path in sorted(glob.glob(os.path.join(HLE, "*.cpp"))):
        for n, line in enumerate(open(path, encoding="utf-8"), 1):
            if "HLE-STATUS" not in line:
                continue
            m = TAG_RE.match(line.rstrip("\n"))
            if not m or m.group(2) not in STATUSES:
                bad.append(f"{path}:{n}: needs `// HLE-STATUS [<service>] <stubbed|partial|done>: <limits>`")
                continue
            name = m.group(1)
            if name in out:
                bad.append(f"{path}:{n}: a second HLE-STATUS line for {name} (first {out[name][2]})")
                continue
            out[name] = (m.group(2), m.group(3), f"{path}:{n}")
    return out


def handed_out():
    txt = open(os.path.join(HLE, "ipc_srv.cpp"), encoding="utf-8").read()
    # The ports ConnectToPort accepts besides srv: (svc_ipc.cpp), e.g. err:f.
    ports = open(os.path.join(HLE, "svc_ipc.cpp"), encoding="utf-8").read()
    extra = [p for p in re.findall(r'__builtin_memcmp\(name, "([^"]+)", \d+\)', ports) if p != "srv:"]
    return ["srv:"] + extra + re.findall(r'^\s*\{"([^"]+)", \d+, kService\w+\},', txt, re.M)


def doc_svcs():
    txt = open(DOC, encoding="utf-8").read()
    return re.findall(r"^\| `(0x[0-9A-F]{2})` \|", txt, re.M)


def main():
    bad = []
    sv = svcs(bad)
    se = services(bad)
    names = handed_out()
    if len(names) < 2:
        bad.append("ipc_srv.cpp: no service name table found (parser out of date)")
    for name in names:
        if name not in se:
            bad.append(f"service {name}: no `// HLE-STATUS [{name}] ...` line in {HLE}/*.cpp")
    for name in se:
        if name not in names:
            bad.append(f"HLE-STATUS [{name}]: srv: does not hand out that service")
    nums = doc_svcs()
    if not nums:
        bad.append(f"{DOC}: no kernel-call rows found (parser out of date)")
    for num in nums:
        if num not in sv:
            bad.append(f"{DOC}: kernel call {num} is not in svc_list.inc")
    if "--check" in sys.argv[1:]:
        if bad:
            print("; ".join(bad[:8]))
            return 1
        print(f"{sum(1 for v in sv.values() if v[1] != 'todo')} kernel calls and {len(se)} services tagged")
        return 0
    if bad:
        print("\n".join("warning: " + b for b in bad), file=sys.stderr)
    print("| Kernel call | Name | Status | Limits | Where |\n| --- | --- | --- | --- | --- |")
    for num in nums:
        name, status, limits, where = sv[num]
        print(f"| `{num}` | {name} | {status} | {limits} | `{where}` |")
    print("\n| Service | Status | Limits | Where |\n| --- | --- | --- | --- |")
    for name in names:
        if name in se:
            status, limits, where = se[name]
            print(f"| `{name}` | {status} | {limits} | `{where}` |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
