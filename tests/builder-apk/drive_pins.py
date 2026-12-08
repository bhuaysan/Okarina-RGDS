#!/usr/bin/env python3
"""The builder app's driver (builder-apk/app/src, android.*) on the host: no JVM test can run it,
so these checks read its source for the three decisions the core's tests cannot reach.

Usage: drive_pins.py <app-src-dir>; prints "ok:"/"FAIL:" lines and exits 1 on a FAIL.

(a) The game package: every package the app installs to, reads signers of or uninstalls comes
    from GameTarget.gamePackage(debuggable()) - no game package literal, no GameTarget.RELEASE or
    DEVELOPMENT - so a debuggable builder can never uninstall the owner's dev.oot3dnative.game.
(b) debuggable() is the builder APK's own ApplicationInfo.FLAG_DEBUGGABLE, not its inverse.
(c) The one-shot request: Drive.handle stores the request's number synchronously (commit(), not
    apply()) and checks fresh() before it starts the work, so a re-delivered intent never builds
    twice (BuildRequest).
"""
import pathlib
import re
import sys

fail = False


def check(cond, what):
    global fail
    print(("ok:   " if cond else "FAIL: ") + what)
    fail |= not cond


src = pathlib.Path(sys.argv[1])
files = sorted(src.rglob("*.java"))
text = {f: f.read_text(encoding="utf-8") for f in files}
drive = next((t for f, t in text.items() if f.name == "Drive.java"), "")
check(bool(drive), "Drive.java found under " + str(src))


def code(t):
    # Comments are not code: drop // lines' tails and /* */ blocks (no string holds either here).
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


all_code = "\n".join(code(t) for t in text.values())
lits = re.findall(r'"dev\.oot3dnative\.(?:game|s36game)[^"]*"', all_code)
check(not lits, "(a) the app names no game package literal" + (": " + ", ".join(lits) if lits else ""))
consts = re.findall(r"GameTarget\.(?:RELEASE|DEVELOPMENT)", all_code)
check(not consts, "(a) the app never uses GameTarget.RELEASE/DEVELOPMENT directly")
uses = re.findall(r"GameTarget\.gamePackage\(([^()]*(?:\([^()]*\))?)\)", all_code)
check(bool(uses) and all(u == "debuggable()" for u in uses),
      "(a) every GameTarget.gamePackage call takes debuggable(): " + ", ".join(uses))

d = code(drive)
m = re.search(r"boolean\s+debuggable\(\)\s*\{\s*return\s*([^;]*);", d)
check(m is not None and re.sub(r"\s", "", m.group(1)) == "(getApplicationInfo().flags&ApplicationInfo.FLAG_DEBUGGABLE)!=0",
      "(b) debuggable() is the builder's own FLAG_DEBUGGABLE" + ("" if m is None else ": " + m.group(1).strip()))

h = re.search(r"void\s+handle\(Intent\s+\w+\)\s*\{(.*?)\n    \}", d, re.S)
body = h.group(1) if h else ""
fr = body.find("BuildRequest.fresh(")
st = body.find("putLong(LAST_REQUEST, r.id).commit()")
wk = body.find("work(")
check(h is not None and 0 <= fr < st < wk and "apply()" not in body[st:wk],
      "(c) handle checks fresh(), commits the request number, then starts the work")

if fail:
    sys.exit(1)
print("PASS drive")
