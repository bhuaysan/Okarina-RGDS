#!/usr/bin/env python3
"""The window (builder/oot3d_builder/gui.py) driven offscreen on the synthetic fixtures.

usage: gui_check.py <builder dir> <fixtures dir> <romtool> <work dir>
Prints one ok:/FAIL: line per check and GUI CHECK: PASS|FAIL; saves a screenshot of each state
to <work dir>/shots/. Needs PySide6 (QT_QPA_PLATFORM is set to offscreen here).
"""
import os
import shutil
import stat
import sys
import time
import zipfile
from pathlib import Path

os.environ["QT_QPA_PLATFORM"] = "offscreen"
sys.path.insert(0, sys.argv[1])
from PySide6.QtWidgets import QApplication  # noqa: E402

from oot3d_builder import gui, keys  # noqa: E402

B, ROMTOOL, WORK = Path(sys.argv[2]), Path(sys.argv[3]).resolve(), Path(sys.argv[4])
SHOTS = WORK / "shots"
shutil.rmtree(WORK, ignore_errors=True)  # keys from an earlier run would change what is shown
SHOTS.mkdir(parents=True)
app = QApplication([])
fails = 0
EN, DE = gui.T["en"], gui.T["de"]


def ok(cond: bool, label: str, detail: str = "") -> None:
    global fails
    if cond:
        print(f"ok:   {label}")
    else:
        fails += 1
        print(f"FAIL: {label}{': ' + str(detail) if detail else ''}")


def settle(w, busy=("checking", "building"), secs: float = 120) -> None:
    t = time.monotonic()
    while (w.state in busy or w.usb_state[0] == "busy") and time.monotonic() - t < secs:
        app.processEvents()
        time.sleep(0.005)
    for _ in range(5):
        app.processEvents()


def window(name: str, template=B / "template.apk", romtool=ROMTOOL, adb=None, lang="en"):
    w = gui.Window(template, romtool, WORK / name / "keys", adb, lang)
    w.out_path = WORK / name / "out.apk"
    w.resize(1000, 680)
    w.show()
    app.processEvents()
    return w


def shot(w, name: str) -> None:
    for _ in range(3):
        app.processEvents()
    w.grab().save(str(SHOTS / f"{name}.png"))


def props(apk_path: Path) -> dict:
    with zipfile.ZipFile(apk_path) as z:
        text = z.read("assets/settings.properties").decode()
    return dict(ln.split("=", 1) for ln in text.splitlines() if "=" in ln)


def inputs_enabled(w) -> list:
    return [x for x in (w.drop_btn, w.rom_change, w.out_change, w.aspect, w.gyro, w.counter,
                        w.sens, w.invert, *w.res_buttons.values()) if x.isEnabled()]


# (1) No ROM yet: the build cannot start.
w = window("main")
ok(w.state == "empty" and w.build_btn.isVisible() and not w.build_btn.isEnabled(),
   "without a ROM Build APK is shown and disabled")
ok(w.foot_note.text() == EN["footer"], "the footer says the builder ships no game data")
shot(w, "1-empty")
# The stone shows through the panels: the window's background is not one flat colour.
img = w.grab().toImage()
tones = {img.pixel(x, y) for x in range(20, 360, 7) for y in range(560, 600, 3)}
ok(len(tones) > 40, f"the stone shows through the left panel ({len(tones)} tones in a patch)")

# (2) Each refusal in its own words, checked on pick.
titles = set()
for fixture, kind in (("encrypted.cci", "encrypted"), ("foreign.cci", "foreign"),
                      ("otherbuild.cci", "revision"), ("badmerkle.cci", "verif"),
                      ("template.apk", "not_card")):
    w.set_rom(B / fixture)
    settle(w)
    want = EN["refuse"][kind][0]
    ok(w.state == "rejected" and w.refusal[0] == kind and w.alert_title.text() == want,
       f"{fixture} is refused on pick as {kind}: \"{want}\"",
       f"{w.state} {w.refusal} {w.alert_title.text()!r}")
    ok(not w.build_btn.isEnabled(), f"{fixture}: Build APK stays disabled")
    titles.add(w.alert_title.text())
    if kind == "encrypted":
        shot(w, "2-rejected")
ok(len(titles) == 5, "the five refusals have five different headlines", titles)
missing = WORK / "no-such.cci"
w.set_rom(missing)
settle(w)
ok(w.state == "rejected" and w.refusal[0] == "unreadable", "a missing file is refused as unreadable",
   w.refusal)

# (3) A good ROM: ready, and the first build will make the key.
w.set_rom(B / "aqee.cci")
settle(w)
ok(w.state == "ready" and w.build_btn.isEnabled(), "a good ROM is checked on pick: ready", w.state)
ok(EN["ready_first_key"] in w.body_label.text(), "before the first build: it says it makes the key")
ok(w.rom_icon is not None, "the ROM's own icon is shown beside its name")
shot(w, "3-ready")

# (4) The build gets the settings as they were when Build was pressed; the inputs are locked.
w.res_buttons["1x"].setChecked(True)
w.aspect.setChecked(False)
w.sens.setValue(57)  # snaps to the slider's 5 % steps
w.invert.setCurrentIndex(3)
w.counter.setChecked(True)
w.language.setCurrentIndex(3)  # German
ok(w.sens.value() == 55, "the sensitivity snaps to 5 % steps", w.sens.value())
w._start_build()
ok(w.state == "building" and not inputs_enabled(w), "while building every input is locked",
   [type(x).__name__ for x in inputs_enabled(w)])
ok(w.cancel_btn.isVisible() and not w.build_btn.isVisible(), "while building Cancel replaces Build")
shot(w, "4-building")
# Widgets changed under a running build (as a stray event could) do not reach the APK.
w.res_buttons["2x"].setChecked(True)
w.aspect.setChecked(True)
w.counter.setChecked(False)
w.language.setCurrentIndex(0)
settle(w)
ok(w.state == "done", "the build ends done", w.state)
got = props(w.out_path) if w.out_path.exists() else {}
want = {"native": "0", "lever": "0", "audio": "1", "gyro": "1", "gyrosens": "55",
        "gyroinvert": "3", "counter": "1", "lang": "3"}
ok(got == want, "the APK holds the settings as they were when Build was pressed", got)
log = w.console.toPlainText()
ok("settings: native=0 lever=0 audio=1 gyro=1 gyrosens=55 gyroinvert=3 counter=1 lang=3" in log,
   "the console prints the build's settings, not the widgets'", log[:200])
ok("signing key: " in log and "BUILD: PASS" in log, "the console ends signing key / BUILD: PASS")
ok(w.own_use.isVisible() and w.own_use.text() == EN["own_use"], "done: the own-use note is shown")
ok(w.key_box.isVisible(), "done after the first build: the key panel is shown")
ok(w.usb_btn.isHidden(), "without adb there is no Install over USB")
shot(w, "5-done")

# (5) The key panel comes back until the key is backed up; export makes the copy and ends it.
w.res_buttons["2x"].setChecked(True)
w._again()
ok(w.state == "ready" and EN["ready_first_key"] not in w.body_label.text(),
   "Build again: ready, and the key already exists")
w._start_build()
settle(w)
ok(w.state == "done" and w.key_box.isVisible(), "a second build without a backup shows the panel again")
backup = WORK / "main" / "backup.pem"
key_file = WORK / "main" / "keys" / keys.KEY_FILE
ok(w.export_key_to(backup), "the key is exported")
ok(backup.read_bytes() == key_file.read_bytes() and stat.S_IMODE(backup.stat().st_mode) == 0o600,
   "the export is the key file's copy, readable by its owner only")
ok(not w.key_box.isVisible(), "after the export the panel is gone")
w2 = window("main")  # a new window over the same key directory
w2.set_rom(B / "aqee.cci")
settle(w2)
w2._start_build()
settle(w2)
ok(w2.state == "done" and not w2.key_box.isVisible(), "a new window remembers the backup")
w2.close()
ok(not w.export_key_to(backup), "an export over an existing file is refused, the backup kept")
ok(backup.read_bytes() == key_file.read_bytes(), "the existing backup is left as it was")

# (6) The language: German in every state shown so far.
w.lang = "de"
w.render()
ok(w.title.text() == DE["done_title"] and w.own_use.text() == DE["own_use"]
   and w.build_btn.text() == DE["build"], "German: the done state's texts")
shot(w, "6-done-de")
w.lang = "en"
w.render()

# (7) A failure after the key was made: the console keeps the key line, the card says so.
fake = WORK / "romtool-no-elf"
fake.write_text(f"#!/bin/sh\n[ \"$1\" = elf ] && {{ echo 'elf: refused' >&2; exit 1; }}\n"
                f"exec '{ROMTOOL}' \"$@\"\n")
fake.chmod(0o755)
f = window("fail", romtool=fake)
f.out_path.parent.mkdir(parents=True, exist_ok=True)
f.out_path.write_text("older file")
f.set_rom(B / "aqee.cci")
settle(f)
f._start_build()
settle(f)
log = f.console.toPlainText()
ok(f.state == "failed" and f.failure[0] == "tool" and f.failure[2],
   "a failed first build: failed, the tool's fault, the key made", f.failure)
ok(EN["failed_key"] in f.alert_body.text() and "signing key (new, kept)" in log,
   "it says the new key was kept (card and console)", f.alert_body.text())
ok("BUILD: FAIL" in log and f.out_path.read_text() == "older file",
   "BUILD: FAIL, the older file at the output kept")
ok(f.retry_btn.isVisible() and f.key_box.isVisible(), "Try again and the key panel are shown")
shot(f, "7-failed")
f.close()

# (8) A ROM that changes after the pick is refused at the build, as a refusal.
chg = WORK / "changes.cci"
chg.write_bytes((B / "aqee.cci").read_bytes())
c = window("changes")
c.set_rom(chg)
settle(c)
chg.write_bytes((B / "encrypted.cci").read_bytes())
c._start_build()
settle(c)
ok(c.state == "rejected" and c.refusal[0] == "encrypted", "a ROM changed after the pick is refused "
   "at the build", (c.state, c.refusal))
c.close()

# (9) Cancel, and closing the window during a build: the older output is kept.
k = window("cancel")
k.out_path.parent.mkdir(parents=True, exist_ok=True)
k.out_path.write_text("older file")
k.set_rom(B / "aqee.cci")
settle(k)
k._start_build()
k._cancel()
settle(k)
ok(k.state == "ready" and k.out_path.read_text() == "older file"
   and not list(k.out_path.parent.glob(".out.apk.*")), "Cancel: back to ready, the older file kept")
# A cancel after the key was made (the check passed): the key is kept and the panel reminds.
k2 = window("cancel-key")
k2.set_rom(B / "aqee.cci")
settle(k2)
real_step = gui.build.build


def late_cancel(*a, **kw):
    prog = kw["progress"]

    def step(x):
        if x >= 0.75:
            k2.cancel.set()
        prog(x)
    kw["progress"] = step
    return real_step(*a, **kw)


gui.build.build = late_cancel
k2._start_build()
settle(k2)
gui.build.build = real_step
log = k2.console.toPlainText()
ok(k2.state == "ready" and (WORK / "cancel-key" / "keys" / keys.KEY_FILE).exists()
   and k2.key_box.isVisible() and "signing key (new, kept)" in log,
   "a cancel after the key was made: the key kept, said so, the panel shown", log[-200:])
k2.close()
k._start_build()
k.close()
ok(k.isVisible(), "closing during a build waits for the build to stop")
settle(k)
ok(not k.isVisible() and k.out_path.read_text() == "older file",
   "then the window closes and the older file is kept")

# (10) Install over USB through a fake adb: none, unauthorized, several, one device.
calls = WORK / "adb-calls.txt"
mode = WORK / "adb-mode"
fake_adb = WORK / "adb"
fake_adb.write_text(f"""#!/bin/sh
echo "$@" >>'{calls}'
m=$(cat '{mode}')
if [ "$1" = devices ]; then
  echo "List of devices attached"
  case $m in
    unauth) printf 'RGDS01\\tunauthorized\\n' ;;
    several) printf 'RGDS01\\tdevice\\nOTHER\\tdevice\\n' ;;
    one|fail) printf 'RGDS01\\tdevice\\n' ;;
  esac
  echo
  exit 0
fi
[ "$m" = fail ] && {{ echo "Failure [INSTALL_FAILED_UPDATE_INCOMPATIBLE]"; exit 1; }}
echo "Performing Streamed Install"; echo "Success"
""")
fake_adb.chmod(0o755)
u = window("usb", adb=fake_adb)
u.set_rom(B / "aqee.cci")
settle(u)
u._start_build()
settle(u)
ok(u.usb_btn.isVisible() and u.usb_btn.isEnabled(), "with adb: Install over USB is offered")
for m, outcome, text in (("none", "none", EN["usb_none"]),
                         ("unauth", "unauthorized", EN["usb_unauthorized"]),
                         ("several", "several", EN["usb_several"]),
                         ("fail", "failed", EN["usb_failed"]),
                         ("one", "done", EN["usb_done"])):
    mode.write_text(m)
    u._install_usb()
    settle(u)
    ok(u.usb_state == (outcome, text) and u.usb_label.isVisible(),
       f"adb with {m}: {outcome}", u.usb_state)
ok(f"-s RGDS01 install -r {u.result.out}" in calls.read_text(),
   "the install is adb -s <the one device> install -r <the APK>")
# A ROM picked or dropped while an install runs is not taken: the outcome must arrive.
mode.write_text("one")
u._install_usb()
u.set_rom(B / "encrypted.cci")
ok(u.state == "done", "no new ROM while an install runs", u.state)
settle(u)
ok(u.usb_state[0] == "done", "the install's outcome still arrives", u.usb_state)
ok(u.foot_note.text() == EN["footer"], "the own-use footer stays in the USB states")
shot(u, "8-usb")

print("GUI CHECK: PASS" if fails == 0 else "GUI CHECK: FAIL")
sys.exit(1 if fails else 0)
