#!/usr/bin/env python3
"""The format gates of docs/assumptions.md and docs/perf.md (ROADMAP item 79), run by tests/docs/run.sh.

  ledger-gate.py rows    every ledger row is at most 300 characters, except the rows listed in
                         tests/docs/ledger-long-rows.txt (rows no round has touched yet; the list
                         only shrinks: a listed row that is now short, or gone, must come off it)
  ledger-gate.py count   IDs are unique; no ID above LEDGER_MAX_ID (the ledger is closed to new rows,
                         ROADMAP D28: a new relied-on fact is an `ASSUMPTION:` comment at the code
                         or a check); no row is lost (full rows + check rows never fall below
                         LEDGER_FLOOR; check rows never below CHECK_FLOOR, so a check row cannot
                         silently turn back into a prose row); every `check` row points at a
                         script that exists in tests/rom/checks/
  ledger-gate.py perf    every docs/perf.md log row has the header's column count and its Setting
                         cell starts with the name (in backticks) of a profile of the Profiles
                         table; `legacy` rows never exceed LEGACY_MAX

The floors are ratchets: a round that adds rows or checks raises them in this file. LEDGER, PERF,
LONGROWS and CHECKS override the paths, for the revert experiments.
"""
import os
import re
import sys

LEDGER_FLOOR = 230   # rows (full + check) at the ledger's close (D28; raised from 225 in round 150 upkeep)
CHECK_FLOOR = 10     # rows turned into checks by round 112
LEGACY_MAX = 17      # perf rows whose Setting is free text (before round 112)
LEDGER_MAX_ID = 370  # D28 closes the ledger after round 119's range (A361-A370, briefed before D28)
LIMIT = 300

ledger = os.environ.get("LEDGER", "docs/assumptions.md")
perf = os.environ.get("PERF", "docs/perf.md")
longrows = os.environ.get("LONGROWS", "tests/docs/ledger-long-rows.txt")
checks = os.environ.get("CHECKS", "tests/rom/checks")


def rows():
    out = []
    for line in open(ledger, encoding="utf-8").read().splitlines():
        m = re.match(r"^\|\s*(A\d+)\s*\|", line)
        if m:
            cells = [c.strip() for c in line.strip().strip("|").split("|")]
            status = re.sub(r"[*_`]", "", cells[2]).split()[0].lower() if len(cells) > 2 and cells[2] else ""
            out.append((m.group(1), line, status, cells))
    return out


def part_rows():
    listed = [l.strip() for l in open(longrows, encoding="utf-8") if l.strip() and not l.startswith("#")]
    byid = {i: line for i, line, _, _ in rows()}
    bad = []
    for i, line in byid.items():
        if len(line) > LIMIT and i not in listed:
            bad.append(f"{i} has {len(line)} characters (max {LIMIT}): shorten it, or it is a new row")
    for i in listed:
        if i not in byid:
            bad.append(f"{i} is listed in {longrows} but not in the ledger")
        elif len(byid[i]) <= LIMIT:
            bad.append(f"{i} is {len(byid[i])} characters now: remove it from {longrows}")
    assert not bad, "; ".join(bad[:8])
    print(f"{len(byid)} rows, {len(listed)} grandfathered over {LIMIT} characters")


def part_count():
    rs = rows()
    ids = [i for i, _, _, _ in rs]
    dup = sorted({i for i in ids if ids.count(i) > 1})
    assert not dup, f"duplicate IDs {dup}"
    new = sorted((i for i in ids if int(i[1:]) > LEDGER_MAX_ID), key=lambda i: int(i[1:]))
    assert not new, (f"{new} above A{LEDGER_MAX_ID}: the ledger takes no new rows (ROADMAP D28) - write "
                     "`ASSUMPTION: <fact>; flips if <what>` at the code that relies on it, or a check")
    chk = [r for r in rs if r[2] == "check"]
    full = len(rs) - len(chk)
    bad = []
    for i, line, _, cells in chk:
        m = re.search(r"`tests/rom/checks/([A-Za-z0-9_.-]+\.sh)`", cells[3] if len(cells) > 3 else "")
        if not m:
            bad.append(f"{i}: a check row names `tests/rom/checks/<name>.sh`")
        elif not os.path.isfile(os.path.join(checks, m.group(1))):
            bad.append(f"{i}: {m.group(1)} does not exist")
    assert not bad, "; ".join(bad)
    assert len(rs) >= LEDGER_FLOOR, f"{len(rs)} rows, floor {LEDGER_FLOOR}: a row was lost (rows are never deleted)"
    assert len(chk) >= CHECK_FLOOR, f"{len(chk)} check rows, floor {CHECK_FLOOR}"
    print(f"{len(rs)} rows = {full} full + {len(chk)} check (floor {LEDGER_FLOOR}/{CHECK_FLOOR}), IDs unique, none above A{LEDGER_MAX_ID}")


def part_perf():
    lines = open(perf, encoding="utf-8").read().splitlines()
    profiles = set()
    inprof = False
    hdr = None
    table = []
    for l in lines:
        if l.startswith("## "):
            inprof = l.strip() == "## Profiles"
        if inprof and l.startswith("| `"):
            profiles.add(l.split("|")[1].strip().strip("`"))
        if l.startswith("| Date |"):
            hdr = len(l.strip().strip("|").split("|"))
            table = []
            continue
        if hdr and l.startswith("|"):
            table.append(l)
        elif hdr and table:
            break
    assert hdr, "no `| Date |` header in docs/perf.md"
    assert profiles, "no profile in the Profiles table"
    bad, legacy = [], 0
    for l in table:
        if l.startswith("| ---"):
            continue
        cells = [c.strip() for c in l.strip().strip("|").split("|")]
        if len(cells) != hdr:
            bad.append(f"row '{cells[0]}' has {len(cells)} columns, the header {hdr}")
            continue
        m = re.match(r"`([^`]+)`", cells[4])
        if not m or m.group(1) not in profiles:
            bad.append(f"row '{cells[0]}' {cells[1][:12]}: Setting names no profile of {sorted(profiles)}")
        elif m.group(1) == "legacy":
            legacy += 1
    if legacy > LEGACY_MAX:
        bad.append(f"{legacy} `legacy` rows (max {LEGACY_MAX}): a new row names a real profile")
    assert not bad, "; ".join(bad[:6])
    print(f"{len(table) - 1} rows of {hdr} columns, profiles {sorted(profiles)}, {legacy} legacy")


parts = {"rows": part_rows, "count": part_count, "perf": part_perf}
if len(sys.argv) != 2 or sys.argv[1] not in parts:
    sys.exit("usage: ledger-gate.py rows|count|perf")
try:
    parts[sys.argv[1]]()
except AssertionError as e:
    print(f"ledger-gate {sys.argv[1]}: {e}")
    sys.exit(1)
