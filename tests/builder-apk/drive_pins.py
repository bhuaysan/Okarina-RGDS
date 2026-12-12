#!/usr/bin/env python3
"""The builder app's driver (builder-apk/app/src, android.*) on the host: no JVM test can run it,
so these checks read its source for the three decisions the core's tests cannot reach.

Usage: drive_pins.py <app-src-dir>; prints "ok:"/"FAIL:" lines and exits 1 on a FAIL.

(a) The game package: every package the app installs to, reads signers of or uninstalls comes
    from GameTarget.gamePackage(debuggable()) - no game package literal, no GameTarget.RELEASE or
    DEVELOPMENT - so a debuggable builder can never uninstall the owner's dev.okarina.game.
(b) Engine.debuggable(c) is the builder APK's own ApplicationInfo.FLAG_DEBUGGABLE, not its inverse.
(c) The one-shot request: Engine.start stores the request's number synchronously (commit(), not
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
# The work behind the driver and the screens lives in Engine.java (item 155 step 4).
drive = next((t for f, t in text.items() if f.name == "Engine.java"), "")
check(bool(drive), "Engine.java found under " + str(src))


def code(t):
    # Comments are not code: drop // lines' tails and /* */ blocks (no string holds either here).
    t = re.sub(r"/\*.*?\*/", "", t, flags=re.S)
    return re.sub(r"//[^\n]*", "", t)


all_code = "\n".join(code(t) for t in text.values())
lits = re.findall(r'"dev\.okarina\.(?:game|s36game)[^"]*"', all_code)
check(not lits, "(a) the app names no game package literal" + (": " + ", ".join(lits) if lits else ""))
consts = re.findall(r"GameTarget\.(?:RELEASE|DEVELOPMENT)", all_code)
check(not consts, "(a) the app never uses GameTarget.RELEASE/DEVELOPMENT directly")
uses = re.findall(r"GameTarget\.gamePackage\(([^()]*(?:\([^()]*\))?)\)", all_code)
check(bool(uses) and all(re.fullmatch(r"debuggable\(\w+\)", u) for u in uses),
      "(a) every GameTarget.gamePackage call takes debuggable(<context>): " + ", ".join(uses))

d = code(drive)
m = re.search(r"boolean\s+debuggable\(Context\s+(\w+)\)\s*\{\s*return\s*([^;]*);", d)
check(m is not None and re.sub(r"\s", "", m.group(2)) == "(" + m.group(1) + ".getApplicationInfo().flags&ApplicationInfo.FLAG_DEBUGGABLE)!=0",
      "(b) debuggable() is the builder's own FLAG_DEBUGGABLE" + ("" if m is None else ": " + m.group(2).strip()))

h = re.search(r"static\s+boolean\s+start\(Activity\s+\w+,\s*BuildRequest\s+\w+\)\s*\{(.*?)\n    \}", d, re.S)
body = h.group(1) if h else ""
fr = body.find("BuildRequest.fresh(")
st = body.find("putLong(LAST_REQUEST, r.id).commit()")
wk = body.find("work(")
check(h is not None and 0 <= fr < st < wk and "apply()" not in body[st:wk],
      "(c) Engine.start checks fresh(), commits the request number, then starts the work")
# Every face of the builder hands a request to Engine.start, none starts the work itself.
faces = [f.name for f, t in text.items() if f.name != "Engine.java" and re.search(r"\bwork\(|\brun\(\w+, \w+, (?:true|false)\)", code(t))]
check(not faces, "(c) no face starts the work past Engine.start" + (": " + ", ".join(faces) if faces else ""))

# (d) The game-settings button: shown only when Flow says so, and it starts the game's own
# SettingsScreen by explicit component, the package from Engine.game (GameTarget's pin).
screen = code(next((t for f, t in text.items() if f.name == "BuilderScreen.java"), ""))
check(len(re.findall(r'if \(FLOW\.gameSettings\(\)\) button\("game_settings"', screen)) == 2,
      "(d) the game-settings button is gated by FLOW.gameSettings() on READY and DONE")
check(re.search(r"new ComponentName\(Engine\.game\(this\),\s*GameTarget\.SETTINGS_CLASS\)", screen) is not None
      and "ActivityNotFoundException" in screen,
      "(d) the game's settings start by explicit component in the game's package; a missing one is caught")

if fail:
    sys.exit(1)
print("PASS drive")
