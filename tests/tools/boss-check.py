#!/usr/bin/env python3
"""tools/boss.py and tools/linux/play.sh state without a device and without game data.

  python3 tests/tools/boss-check.py <work dir>

boss.py: each boss's age, a base made again only when one of its inputs changed or the last one
failed, room-state.py asked for the boss's entrance, age and the reset, and the device check's
refusals. play.sh state runs its real scripts over a fake ssh, which runs them here with /data and
/run moved into the work dir: the state becomes slot 1 of the experiment's folder and is copied
again only when slot 1 differs, the save is fresh each time, the start's options are in
next-run.txt, the player's folder keeps every byte, and a running game, a state without
renderer.bin and an option with a shell character are refused.
Last line: `BOSS CHECK: PASS <n> cases` or FAIL.
"""
import contextlib
import importlib.util
import io
import os
import re
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
W = os.path.abspath(sys.argv[1])
shutil.rmtree(W, ignore_errors=True)
cases, fails = 0, []


def check(name, ok, detail=""):
    global cases
    cases += 1
    if not ok:
        fails.append("%s: %s" % (name, detail))


def put(path, text, mode=0o644):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    os.chmod(path, mode)


def tree(d):
    return {os.path.relpath(os.path.join(p, f), d): open(os.path.join(p, f), "rb").read()
            for p, _, fs in os.walk(d) for f in fs}


# --- the fake device --------------------------------------------------------------------------
DEV, BIN, OUT = W + "/dev", W + "/bin", W + "/out"
OKA, PLAYER = DEV + "/data/okarina", DEV + "/data/okarina/build1"
put(BIN + "/ssh", """#!/bin/sh
while [ $# -gt 0 ]; do case "$1" in -o) shift 2 ;; *) break ;; esac; done
shift
[ ! -e "$FAKE/away" ] || { echo "ssh: no route" >&2; exit 255; }
move() { sed -e "s:/data/:$FAKE/data/:g" -e "s:/run/banana:$FAKE/run/banana:g"; }
cmd=$(printf '%s' "$*" | move)
echo "$cmd" >>"$FAKE/calls"
case "$cmd" in "sh -s"*) move >"$FAKE/script"; exec sh -c "$cmd" <"$FAKE/script" ;; *) exec sh -c "$cmd" ;; esac
""", 0o755)
# The game runs from the launch file until it is asked for once more; its pid is no process.
put(BIN + "/pgrep", """#!/bin/sh
case "$*" in *okarina-linux*) ;; *) exit 1 ;; esac
if [ -e "$FAKE/busy" ]; then echo 999999999; exit 0; fi
[ -e "$FAKE/run/banana/launch" ] || exit 1
rm "$FAKE/run/banana/launch"; echo 999999999
""", 0o755)
put(BIN + "/sleep", "#!/bin/sh\nexit 0\n", 0o755)
ENV = dict(os.environ, FAKE=DEV, PLUS="fake", PLAY_OUT=OUT, PATH=BIN + ":" + os.environ["PATH"])
ENV.pop("REPLAY_TAG", None)
ENV.pop("DUMP", None)
os.makedirs(DEV + "/run/banana")
put(OKA + "/okarina-linux", "#!/bin/sh\necho '  --state NAME  x'\n", 0o755)
put(OKA + "/libguest.so", "guest")
put(OKA + "/run.sh", "# next-run.txt\n")
put(OKA + "/logs/okarina-1.log", "okarina: exit 0\n")
put(DEV + "/data/banana/logs/banana-ui.log", "menu\n")
put(DEV + "/data/roms/3ds/Game (USA).cci", "dump")
put(PLAYER + "/code.elf", "elf")
put(PLAYER + "/save/savedata/save00.bin", "the player's")
put(PLAYER + "/shader-cache/a.bin", "shader")
put(PLAYER + "/states/slot1/guest.bin", "the player's slot")
before = tree(PLAYER)

STATE, SAVE = W + "/state", W + "/save100"
put(STATE + "/guest.bin", "guest state")
put(STATE + "/renderer.bin", "renderer state")
put(SAVE + "/save00.bin", "all hearts")
put(SAVE + "/system.dat", "system")
put(SAVE + "/notes.txt", "not a save")


def play(*args):
    r = subprocess.run(["sh", "tools/linux/play.sh", "state", *args], cwd=ROOT, env=ENV,
                       capture_output=True, text=True, stdin=subprocess.DEVNULL)
    return r.returncode, r.stdout + r.stderr


R = OKA + "/replay/boss"
rc, out = play(STATE, SAVE, "gohma", "--frames", "9")
check("a start", rc == 0 and "copying the state" in out, out)
check("the state is slot 1", tree(R + "/states") == {"slot1/guest.bin": b"guest state",
                                                     "slot1/renderer.bin": b"renderer state"}, out)
check("the save's files alone", tree(R + "/state-save") == {"savedata/save00.bin": b"all hearts",
                                                            "savedata/system.dat": b"system"})
line = open(OKA + "/next-run.txt").read() if os.path.exists(OKA + "/next-run.txt") else "none"
check("the start's options", line == "--files %s --save state-save --state slot1 --frames 9\n" % R, line)
runs = os.listdir(OUT + "/boss") if os.path.isdir(OUT + "/boss") else []
check("the run's folder", len(runs) == 1 and runs[0].endswith("-gohma") and
      {"okarina.log", "guest.log", "mem.txt", "state.txt"} <= set(os.listdir(OUT + "/boss/" + runs[0])), str(runs))
put(R + "/state-save/savedata/save00.bin", "hurt")
rc, out = play(STATE, SAVE, "gohma")
check("the same state is not copied again", rc == 0 and "copying" not in out, out)
check("the save is fresh", open(R + "/state-save/savedata/save00.bin").read() == "all hearts")
put(R + "/states/slot1/guest.bin", "saved over from the menu")
rc, out = play(STATE, SAVE, "gohma")
check("a slot 1 saved over is replaced", rc == 0 and "copying" in out and
      open(R + "/states/slot1/guest.bin").read() == "guest state", out)
put(DEV + "/busy", "")
rc, out = play(STATE, SAVE, "gohma")
check("a running game is left alone", rc == 1 and "a game is running" in out and
      not os.path.exists(DEV + "/run/banana/launch"), out)
os.remove(DEV + "/busy")
rc, out = play(STATE, SAVE, "gohma", "--shot;reboot")
check("a shell character refused", rc == 2 and "the options take" in out, out)
os.rename(STATE + "/renderer.bin", STATE + "/r")
rc, out = play(STATE, SAVE, "gohma")
check("a state without renderer.bin refused", rc == 2 and "no guest.bin and renderer.bin" in out, out)
rc, out = play(SAVE, STATE, "gohma")
check("the two folders swapped refused", rc == 2, out)
check("the player's folder keeps every byte", tree(PLAYER) == before)

# --- boss.py ------------------------------------------------------------------------------------
B = W + "/build"
for f, text in (("guest/guest", "guest"), ("import/code.elf", "elf"), ("pica-replay", "pica")):
    put(B + "/" + f, text)
os.environ.update(ENV, BUILD=B, SAVE_100=SAVE, ROM="/rom.cci")
spec = importlib.util.spec_from_file_location("boss", ROOT + "/tools/boss.py")
boss = importlib.util.module_from_spec(spec)
spec.loader.exec_module(boss)


def call(f, *a):
    """(exit code, output) of f, a refusal's sys.exit included."""
    buf, code = io.StringIO(), 0
    with contextlib.redirect_stdout(buf), contextlib.redirect_stderr(buf):
        try:
            f(*a)
        except SystemExit as e:
            code = e.code
    return code, buf.getvalue()


ages = {b[0]: b[3] for b in boss.BOSSES}
check("the ages", ages == dict(
    [(k, "child") for k in ("gohma", "king-dodongo", "barinade")] +
    [(k, "adult") for k in ("phantom-ganon", "volvagia", "morpha", "bongo-bongo", "twinrova")]), str(ages))
check("scenes and entrances differ", len({b[4] for b in boss.BOSSES}) == len({b[5] for b in boss.BOSSES}) == 8)
check("play.sh takes every id", all(re.fullmatch(r"[A-Za-z0-9._-]+", b[0]) for b in boss.BOSSES))

ran, broken = [], False


def fake_run(*cmd, env=None):
    ran.append(cmd)
    if cmd[1].endswith("scene-sweep.py"):
        if broken:
            boss.die("the base failed")
        put(cmd[3] + "/renderer.bin", "r")


boss.run = fake_run
kinds = lambda: [os.path.basename(c[1]) for c in ran]
call(boss.prepare, [boss.find("gohma")])
check("the first prepare makes the base, then the state", kinds() == ["scene-sweep.py", "room-state.py"], str(ran))
a = " ".join(ran[-1])
check("Gohma's state", "--entrance 1039 --age child --time day --reset-scene" in a, a)
ran.clear()
call(boss.prepare, [boss.find("morpha")])
check("a second prepare keeps the base", kinds() == ["room-state.py"] and
      "--entrance 1047 --age adult" in " ".join(ran[0]), str(ran))
for f in (B + "/guest/guest", B + "/import/code.elf", B + "/pica-replay", SAVE + "/save00.bin"):
    old = open(f).read()
    put(f, old + "!")
    ran.clear()
    call(boss.prepare, [])
    check("a changed %s makes the base again" % os.path.basename(f), kinds() == ["scene-sweep.py"], str(ran))
    put(f, old)
broken = True
check("a failed base is named", call(boss.prepare, [])[0] == 1)
broken = False
put(B + "/boss/base/renderer.bin", "half")
ran.clear()
call(boss.prepare, [])
check("a failed base is not taken for a good one", kinds() == ["scene-sweep.py"], str(ran))
check("an unknown boss refused", call(boss.find, "ganon")[0] == 2)

code, out = call(boss.check)
check("the device fits", code == 0 and "fake is ready" in out, out)
put(OKA + "/libguest.so", "another guest")
code, out = call(boss.check)
check("another guest refused", code == 1 and "libguest.so is not this build's" in out, out)
put(OKA + "/libguest.so", "guest")
put(OKA + "/okarina-linux", "#!/bin/sh\necho '  --save NAME  x'\n", 0o755)
code, out = call(boss.check)
check("an okarina-linux without --state refused", code == 1 and "knows no --state" in out, out)
put(DEV + "/away", "")
code, out = call(boss.check)
check("a device that does not answer", code == 1 and "does not answer" in out, out)

for f in fails:
    print("FAIL " + f)
print("BOSS CHECK: " + ("FAIL %d of %d" % (len(fails), cases) if fails else "PASS %d cases" % cases))
sys.exit(1 if fails else 0)
