#!/usr/bin/env python3
"""The builder core as the window uses it: each refusal's kind, the build's progress, a cancel.

usage: core_check.py <builder dir> <fixtures dir> <romtool> <work dir>
Prints one ok:/FAIL: line per check and CORE CHECK: PASS|FAIL. The fixtures are
tests/builder/make_fixtures.py's (synthetic, no ROM data).
"""
import sys
from pathlib import Path

sys.path.insert(0, sys.argv[1])
from oot3d_builder import build, rom  # noqa: E402
from oot3d_builder.settings import Settings  # noqa: E402

B, ROMTOOL, WORK = Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4])
WORK.mkdir(parents=True, exist_ok=True)
fails = 0


def ok(cond: bool, label: str, detail: str = "") -> None:
    global fails
    if cond:
        print(f"ok:   {label}")
    else:
        fails += 1
        print(f"FAIL: {label}{': ' + detail if detail else ''}")


# Each refusal names its kind: the window words each one for the player.
cut = WORK / "cut.cci"
cut.write_bytes((B / "aqee.cci").read_bytes()[:0x1000])
for name, path, want in (("an encrypted ROM", B / "encrypted.cci", "encrypted"),
                         ("another title", B / "foreign.cci", "foreign"),
                         ("another build", B / "otherbuild.cci", "revision"),
                         ("a ROM verif refuses", B / "badmerkle.cci", "verif"),
                         ("a file that is no card image", B / "template.apk", "not_card"),
                         ("a file cut short", cut, "cut_short")):
    try:
        rom.verify(path, ROMTOOL)
        ok(False, f"{name} is refused", "verify passed")
    except rom.RomError as e:
        ok(e.kind == want, f"{name} is refused as {want}", f"kind {e.kind}: {e}")
try:
    rom.verify(B / "aqee.cci", WORK / "no-romtool")
    ok(False, "a missing romtool is refused")
except rom.RomError as e:
    ok(e.kind == "tool", "a missing romtool is the tool's fault, not the ROM's", e.kind)

# Progress: from 0 to 1, never backwards.
seen: list[float] = []
r = build.build(B / "aqee.cci", WORK / "p.apk", B / "template.apk", ROMTOOL, Settings(),
                WORK / "keys", log=lambda _: None, progress=seen.append)
ok(bool(seen) and seen[0] == 0.0 and seen[-1] == 1.0, "progress starts at 0 and ends at 1",
   f"{seen[:1]}..{seen[-1:]}")
ok(all(a <= b for a, b in zip(seen, seen[1:])), "progress never goes backwards")
ok(len(seen) > 5, f"progress moves while copying and signing ({len(seen)} reports)")

# A cancel (the callback raises) at any point, the last one included: the older file at the
# output is kept and no temporary file is left.
for at in (0.0, 0.5, 0.95, 1.0):
    out = WORK / "keep.apk"
    out.write_text("older file")

    def stop(x: float, at: float = at) -> None:
        if x >= at:
            raise build.Cancelled()
    try:
        build.build(B / "aqee.cci", out, B / "template.apk", ROMTOOL, Settings(), WORK / "keys",
                    log=lambda _: None, progress=stop)
        ok(False, f"a cancel at {at} stops the build")
    except build.Cancelled:
        left = list(WORK.glob(".keep.apk.*"))
        ok(out.read_text() == "older file" and not left,
           f"a cancel at {at:.2f} keeps the older file and leaves no temporary file", f"{left}")

print("CORE CHECK: PASS" if fails == 0 else "CORE CHECK: FAIL")
sys.exit(1 if fails else 0)
