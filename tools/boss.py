#!/usr/bin/env python3
"""Fight a boss again on the RG DS Plus: the 100 % save, the boss's room, the boss alive.

  python3 tools/boss.py                      the window (PySide6)
  python3 tools/boss.py list                 the bosses
  python3 tools/boss.py check                the device is there and holds this build
  python3 tools/boss.py prepare [<boss>]     the savestates on the host, no device (all, or one)
  python3 tools/boss.py start <boss> [okarina-linux options]
                                             prepare, copy to the device, start, wait for the end

How: tools/scene-sweep.py base makes a savestate of the save once (file 1 loaded, Link in the
Temple of Time); tools/room-state.py make turns it into one that changes to the boss's room as
Link's right age with the room's save record zeroed; tools/linux/play.sh state starts the game
from it in /data/okarina/replay/boss. The player's folder, with its save and caches, is only read.
In the game, the in-game menu's load of slot 1 starts the same fight again.

$SAVE_100 is the save's folder (default savefiles/ocarinaoftime_3ds_100), $ROM the dump (default
the one USA .cci in romfile/, with the RomFS range derived as scene-sweep.py does), $BUILD the
build folder; the states are in <build>/boss. PLUS is the device's SSH name, as for play.sh.

The entrances are the game's own table's (scene-sweep.py entrances, USA Rev 1). Seen on the host
on 2026-12-15 with pica-live from the 100 % save: every room loads with the age below and that
age's own equipment. Six bosses were seen in the pictures; King Dodongo and Phantom Ganon, whom
Link reaches later, stand in the game's own list of bosses, which is empty without the reset.
"""
import glob
import hashlib
import os
import shlex
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.environ.get("BUILD", os.path.join(ROOT, "build"))
WORK = os.path.join(BUILD, "boss")
SAVE = os.environ.get("SAVE_100", os.path.join(ROOT, "savefiles/ocarinaoftime_3ds_100"))
INPUT, FRAME = "docs/input/load-file1.input", "1700"   # Link stands with control (the script's head)
PLAY = os.path.join(ROOT, "tools/linux/play.sh")

# id, name, place, Link's age, scene, entrance, what to know before the fight
BOSSES = (
    ("gohma", "Gohma", "Inside the Deku Tree", "child", 17, 1039, ""),
    ("king-dodongo", "King Dodongo", "Dodongo's Cavern", "child", 18, 1035,
     "The cracked floor needs a bomb, as on a first visit."),
    ("barinade", "Barinade", "Inside Jabu-Jabu's Belly", "child", 19, 769, ""),
    ("phantom-ganon", "Phantom Ganon", "Forest Temple", "adult", 20, 12, ""),
    ("volvagia", "Volvagia", "Fire Temple", "adult", 21, 773,
     "The room's heat timer runs unless Link wears the Goron Tunic."),
    ("morpha", "Morpha", "Water Temple", "adult", 22, 1047, ""),
    ("bongo-bongo", "Bongo Bongo", "Shadow Temple", "adult", 24, 1043,
     "Jump into the hole."),
    # Entrance 141 is the hall before the fight; 1516 (spawn 2) starts in it.
    ("twinrova", "Twinrova", "Spirit Temple", "adult", 23, 1516, "Starts in the fight."),
)


def die(msg, code=1):
    print("boss: " + msg, file=sys.stderr, flush=True)
    sys.exit(code)


def say(msg):
    print("boss: " + msg, flush=True)


def find(ident):
    for b in BOSSES:
        if b[0] == ident:
            return b
    die("no boss %r; one of: %s" % (ident, " ".join(b[0] for b in BOSSES)), 2)


def dump():
    """$ROM, else the one USA dump in romfile/."""
    if os.environ.get("ROM"):
        return os.environ["ROM"]
    found = glob.glob(os.path.join(ROOT, "romfile", "*(USA)*.cci"))
    if len(found) != 1:
        die("%d USA .cci files in romfile/, not one: set ROM=<file>" % len(found), 2)
    return found[0]


def sha256(path, h=None):
    h = h or hashlib.sha256()
    with open(path, "rb") as f:
        while block := f.read(1 << 20):
            h.update(block)
    return h


def base_key():
    """What the base state depends on: the guest and the image (a load refuses a state of another
    image or format), the renderer's program (renderer.bin is its memory's layout), the save and
    the input script."""
    save = sorted(glob.glob(os.path.join(SAVE, "save0?.bin")) + glob.glob(os.path.join(SAVE, "system.dat")))
    if not any(os.path.basename(f).startswith("save0") for f in save):
        die("%s holds no save0N.bin: set SAVE_100=<folder>" % SAVE, 2)
    h = hashlib.sha256()
    for f in [os.path.join(BUILD, "guest/guest"), os.path.join(BUILD, "import/code.elf"),
              os.path.join(BUILD, "pica-replay"), os.path.join(ROOT, INPUT)] + save:
        if not os.path.isfile(f):
            die("missing " + f, 2)
        h.update(os.path.basename(f).encode() + b"\0" + sha256(f).digest())
    return h.hexdigest() + " " + FRAME


def run(*cmd, env=None):
    r = subprocess.run(cmd, cwd=ROOT, env=env)
    if r.returncode != 0:
        die("%s exited %d" % (" ".join(shlex.quote(c) for c in cmd[:3]), r.returncode))


def prepare(bosses):
    """The bosses' states in <build>/boss/<id>, the base made again only when base_key changed."""
    base, key_file, key = os.path.join(WORK, "base"), os.path.join(WORK, "base.key"), base_key()
    held = open(key_file).read().strip() if os.path.isfile(key_file) else ""
    if held != key or not os.path.isfile(os.path.join(base, "renderer.bin")):
        say("making the base state from %s (about half a minute)" % SAVE)
        if os.path.exists(key_file):
            os.remove(key_file)   # a base that fails half-way is never taken for a good one
        run(sys.executable, "tools/scene-sweep.py", "base", base, "--save", SAVE, "--input", INPUT,
            "--frame", FRAME, env=dict(os.environ, ROM=dump(), BUILD=BUILD))
        if not os.path.isfile(os.path.join(base, "renderer.bin")):
            die("the base has no renderer.bin: see %s/base.meta" % base)
        with open(key_file, "w") as f:
            f.write(key + "\n")
    for b in bosses:
        run(sys.executable, "tools/room-state.py", "make", base, os.path.join(WORK, b[0]),
            "--entrance", str(b[5]), "--age", b[3], "--time", "day", "--reset-scene",
            env=dict(os.environ, BUILD=BUILD))


def check():
    """The device answers and its programs fit the states made here."""
    plus = os.environ.get("PLUS", "banana")
    r = subprocess.run(["ssh", "-o", "BatchMode=yes", "-o", "ConnectTimeout=10", plus,
                        "cd /data/okarina && sha256sum libguest.so */code.elf; "
                        "./okarina-linux --help 2>&1 | grep -c -e --state"],
                       capture_output=True, text=True, stdin=subprocess.DEVNULL)
    lines = r.stdout.split("\n")
    sums = {}
    for line in lines:
        w = line.split()
        if len(w) == 2:
            sums.setdefault(os.path.basename(w[1]), set()).add(w[0])
    if not sums:
        die("%s does not answer or has no Okarina: %s" % (plus, (r.stderr or "no output").strip()))
    for name, mine in (("libguest.so", "guest/guest"), ("code.elf", "import/code.elf")):
        if sha256(os.path.join(BUILD, mine)).hexdigest() not in sums.get(name, ()):
            die("the device's %s is not this build's %s: a state made here would be refused. "
                "Package and install first (tools/linux/package.sh, play.sh install)" % (name, mine))
    if "0" in lines:
        die("the installed okarina-linux knows no --state: package and install first "
            "(tools/linux/build.sh, package.sh, play.sh install)")
    say("%s is ready" % plus)


def start(ident, options):
    b = find(ident)
    check()
    prepare([b])
    say("%s, %s, %s Link%s" % (b[1], b[2], b[3], ": " + b[6] if b[6] else ""))
    sys.stdout.flush()
    return subprocess.run(["sh", PLAY, "state", os.path.join(WORK, b[0]), SAVE, b[0], *options],
                          cwd=ROOT).returncode


# --- the window -----------------------------------------------------------------------------
def window():
    try:
        from PySide6.QtCore import QProcess, QProcessEnvironment, Qt
        from PySide6.QtWidgets import (QApplication, QGridLayout, QGroupBox, QHBoxLayout, QLabel,
                                       QMessageBox, QPlainTextEdit, QPushButton, QVBoxLayout, QWidget)
    except ImportError:
        die("the window needs PySide6 (pip install PySide6); without it: boss.py start <boss>", 2)

    class Window(QWidget):
        def __init__(self):
            super().__init__()
            self.setWindowTitle("Okarina: boss fights on the RG DS Plus")
            self.resize(760, 560)
            self.buttons, self.rest = [], ""
            groups = QHBoxLayout()
            for age, title in (("child", "Kid Link"), ("adult", "Adult Link")):
                box, grid = QGroupBox(title), QGridLayout()
                for i, b in enumerate(x for x in BOSSES if x[3] == age):
                    button = QPushButton("%s\n%s" % (b[1], b[2]))
                    button.setMinimumHeight(52)
                    button.setToolTip(b[6])
                    button.clicked.connect(lambda _=False, b=b: self.go(b[1], "start", b[0]))
                    cols = 1 if age == "child" else 2
                    grid.addWidget(button, i // cols, i % cols)
                    self.buttons.append(button)
                box.setLayout(grid)
                groups.addWidget(box, 1 if age == "child" else 2)
            self.status = QLabel()
            self.status.setWordWrap(True)
            self.again = QPushButton("Check the device")
            self.again.clicked.connect(lambda: self.go("", "check"))
            self.buttons.append(self.again)
            row = QHBoxLayout()
            row.addWidget(self.status, 1)
            row.addWidget(self.again)
            self.log = QPlainTextEdit(readOnly=True, maximumBlockCount=2000)
            self.log.setLineWrapMode(QPlainTextEdit.LineWrapMode.NoWrap)
            layout = QVBoxLayout(self)
            layout.addLayout(groups)
            layout.addLayout(row)
            layout.addWidget(self.log, 1)
            self.proc = QProcess(self)
            self.proc.setProcessChannelMode(QProcess.ProcessChannelMode.MergedChannels)
            env = QProcessEnvironment.systemEnvironment()
            env.insert("PYTHONUNBUFFERED", "1")
            self.proc.setProcessEnvironment(env)
            self.proc.readyReadStandardOutput.connect(self.read)
            self.proc.finished.connect(self.ended)
            self.go("", "check")

        def go(self, name, *args):
            if self.proc.state() != QProcess.ProcessState.NotRunning:
                return
            self.name, self.last, self.rest = name, "", ""
            for b in self.buttons:
                b.setEnabled(False)
            self.status.setText("Starting %s …" % name if name else "Asking the device …")
            self.proc.start(sys.executable, [os.path.abspath(__file__), *args])

        def read(self):
            text = self.rest + bytes(self.proc.readAllStandardOutput()).decode("utf-8", "replace")
            *lines, self.rest = text.split("\n")
            for line in lines:
                self.line(line)

        def line(self, line):
            if line.startswith("mem "):   # play.sh's memory line every 10 s: kept in the run's folder
                return
            if line.strip():
                self.last = line
            if line.startswith("play: the game runs"):
                self.status.setText("%s runs. Hold the home key 1.5 s to end; load slot 1 in the "
                                    "in-game menu to fight again." % self.name)
            self.log.appendPlainText(line)

        def ended(self, code, _status):
            self.read()
            if self.rest:
                self.line(self.rest)
                self.rest = ""
            for b in self.buttons:
                b.setEnabled(True)
            if code != 0:
                self.status.setText("Not done: " + self.last)
            else:
                self.status.setText("%s has ended." % self.name if self.name else "The device is ready.")

        def closeEvent(self, event):
            if self.proc.state() != QProcess.ProcessState.NotRunning and self.name:
                yes = QMessageBox.StandardButton.Yes
                if QMessageBox.question(self, "Close?", "A game already started goes on, but its log is "
                                        "not fetched. Close anyway?") != yes:
                    event.ignore()
                    return
            self.proc.finished.disconnect()
            self.proc.terminate()
            self.proc.waitForFinished(2000)
            event.accept()

    app = QApplication(sys.argv[:1])
    w = Window()
    w.show()
    return app.exec()


def main(argv):
    cmd, a = argv[1] if len(argv) > 1 else "", argv[2:]
    if cmd == "" and not a:
        return window()
    if cmd == "list" and not a:
        for b in BOSSES:
            print("%-14s %-14s %-25s %s" % (b[0], b[1], b[2], b[3]))
        return 0
    if cmd == "check" and not a:
        check()
        return 0
    if cmd == "prepare" and len(a) <= 1:
        prepare([find(a[0])] if a else BOSSES)
        return 0
    if cmd == "start" and a:
        return start(a[0], a[1:])
    print(__doc__.split("\n\n")[1], file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
