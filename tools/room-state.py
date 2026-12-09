#!/usr/bin/env python3
"""A savestate that starts the player in a chosen room, for the app on the RG DS.

  python3 tools/room-state.py make <work> <out-state> (--entrance N | --scene S)
                                   [--age child|adult] [--time day|night|<0..0xffff>]
                                   [--reset-scene] [--elf <code.elf>]
  python3 tools/room-state.py push <out-state> <name>

<work> is a scene sweep base (`python3 tools/scene-sweep.py base <work> --save <dir> --input
<script> --frame <n>`: base.state, renderer.bin, base.meta with `pica ok`), e.g. the owner's
100 % save: `--save Savefiles/<dir> --input docs/input/load-file1.input --frame 1700`.

`make` copies <work>/base.state to <out-state> with the game told to change to the entrance on
its next frame and the variant's age / time (tools/scene-sweep.py patch_state: the game's own
scene change, as if Link walked into an exit), puts <work>/renderer.bin beside it, and makes the
HID record one of a run without --input-script (below). --scene S takes the first entrance that
loads S with the setup the state's age and time give (scene-sweep.py first_entrances,
variant_setup). --reset-scene zeroes the 28-byte save record of the scene the entrance loads:
the room's chests, switches, clear and visited flags as on a first visit - a beaten boss fights
again. Prints the entrance, the scene, the setup and the record it reset.

`push` copies <out-state> into the app's private storage on the device, `files/states/<name>`
(adb from $ADB, default the SDK's under ~/Tools; the device from ANDROID_SERIAL), through
/data/local/tmp/oot3ds/<name>, and prints the `am start` line that starts the run there. It
refuses a name that is not [A-Za-z0-9_-]+ and a <name> the app already holds: it never removes
anything on the device (AGENTS.md §1, Device).

The scene record (code.elf, llvm-objdump): the game indexes SAVE by 28 * scene and reads or
ORs a word at +0x104 of it - 0x00470F10-0x00470F28 (the current scene's word, ORed with a bit
from a table indexed by a room number below 8) and 0x004428A0-0x004428A8 (the scene at
[r9 + 146], tested against a bit table).
ASSUMPTION: the record of scene s is the 28 bytes at SAVE + 0xF0 + 28 * s (seven words; the
+0x104 word is its sixth); observed in the owner's 100 % save, the records of scenes 17-22 each
start a pattern at that offset, and zeroing scene 19's brought its boss back on the RG DS
(2026-12-08). Flips if a reset changes a neighbouring room or leaves a beaten boss beaten.

The HID record (docs/savestate.md, runtime/hle/state.h StateHid, ipc_hid.cpp
hid_state_check): a load refuses a state saved with another --input-script than its own, and
the app runs the guest without one. `make` sets the script's lines, cursor, anchors and anchor
cursor to 0, the hash to that of the empty script (FNV-1a 64 over the two zero counts), the held
buttons and circle pad to none, and drops the HIDANCHOR records. A host run of <out-state>
therefore also goes without --input-script.
"""
import importlib.util
import os
import re
import shutil
import struct
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
_spec = importlib.util.spec_from_file_location("scene_sweep", os.path.join(ROOT, "tools/scene-sweep.py"))
ss = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(ss)

RECORD, RECORD_SIZE = 0xF0, 28        # SAVE + RECORD + RECORD_SIZE * scene (ASSUMPTION above)
REC_HID, REC_HIDANCHOR = 12, 13       # docs/savestate.md, guest.bin's records
HID_SIZE = 136                        # sizeof(StateHid), format 4
HID_PAD, HID_CPAD, HID_SCRIPT, HID_HASH = 6 * 4, 7 * 4, 12 * 4, 20 * 4   # StateHid offsets
ADB = os.environ.get("ADB", os.path.expanduser("~/Tools/android-sdk/platform-tools/adb"))
APP = "dev.okarina.app"
STAGE = "/data/local/tmp/oot3ds/"


def die(msg):
    print("room-state: " + msg, file=sys.stderr)
    sys.exit(2)


def empty_script_hash():
    """ipc_hid.cpp script_hash() with no script: FNV-1a 64 over the line and anchor counts, 0."""
    h = 14695981039346656037
    for _ in range(8):
        h = (h * 1099511628211) & (2 ** 64 - 1)
    return h


def without_script(blob):
    """blob with its HID record as saved without --input-script and no HIDANCHOR record."""
    out, found = bytearray(blob[:ss.HEADER]), 0
    for t, off, n in ss.records(blob):
        if t == REC_HIDANCHOR:
            continue
        pay = bytearray(blob[off:off + n])
        if t == REC_HID:
            if n != HID_SIZE:
                die("the HID record is %d bytes, not %d: another state format" % (n, HID_SIZE))
            struct.pack_into("<II", pay, HID_PAD, 0, 0)
            struct.pack_into("<IIII", pay, HID_SCRIPT, 0, 0, 0, 0)
            struct.pack_into("<Q", pay, HID_HASH, empty_script_hash())
            found += 1
        out += struct.pack("<II", t, n) + pay
    if found != 1:
        die("the state holds %d HID records, not one" % found)
    return bytes(out)


def cmd_make(work, out, entrance, scene, variant, reset, elf_path):
    base = os.path.join(work, "base.state")
    for f in (os.path.join(base, "guest.bin"), os.path.join(work, "renderer.bin")):
        if not os.path.isfile(f):
            die("no %s: make <work> with `scene-sweep.py base` first" % f)
    blob = ss.load_state(base)
    without_script(blob)   # refuses a state of another HID format before <out-state> is made
    # The play state's words move with the image's region; the image tells it (without one: USA).
    elf = ss.Elf(elf_path) if os.path.isfile(elf_path) else None
    table = ss.entrance_table(elf) if elf is not None else None
    plays = ss.find_play(blob)
    if len(plays) != 1:
        die("%d play states in the base, not one" % len(plays))
    blockers = ss.variant_blockers(blob) if variant != (None, None) else []
    if blockers:
        die("the base would ignore --age / --time: " + "; ".join(blockers))
    _, _, setup = ss.variant_setup(blob, variant)
    if (scene is not None or reset) and table is None:
        table = ss.entrance_table(ss.Elf(elf_path))   # the file's absence is its error
    if not (scene is not None or reset):
        table = None
    if scene is not None:
        # The first entrance whose own scene byte (setup 0) and whose setup's both name the
        # scene; not first_entrances(elf, setup) alone: with setup 3 that names the entrance
        # three before the scene's own, a slot of another place's group.
        own = [e for e, s in table if s == scene]
        if not own:
            die("no entrance names scene %d" % scene)
        fit = [e for e in own if ss.loaded_scene(table, e, setup) == scene]
        if not fit:
            die("entrance %d loads scene %s with setup %d, not %d: give --entrance"
                % (own[0], ss.loaded_scene(table, own[0], setup), setup, scene))
        entrance = fit[0]
    loads = ss.loaded_scene(table, entrance, setup) if table else None
    if reset and loads is None:
        die("entrance %d with setup %d is past the entrance table" % (entrance, setup))
    ss.patch_state(base, out, plays[0], entrance, variant)
    blob = ss.load_state(out)
    if reset:
        rec = ss.SAVE + RECORD + RECORD_SIZE * loads
        blob = ss.patch_blob(blob, [(rec, bytes(RECORD_SIZE))])
    blob = without_script(blob)
    with open(os.path.join(out, "guest.bin"), "wb") as f:
        f.write(blob)
    shutil.copyfile(os.path.join(work, "renderer.bin"), os.path.join(out, "renderer.bin"))
    print("room-state: %s: entrance %d, setup %d%s%s, no input script" % (
        out, entrance, setup, "" if loads is None else ", scene %d" % loads,
        ", record 0x%08x reset" % rec if reset else ""))


def adb(*args, check=True):
    r = subprocess.run([ADB, *args], capture_output=True, text=True)
    if check and r.returncode != 0:
        die("adb %s: exit %d: %s" % (" ".join(args), r.returncode, (r.stderr or r.stdout).strip()))
    return r


def device_range():
    """<offset>:<size> of the ROM the device runs: ROM's own range (<file>[:<offset>:<size>],
    derived by `romtool romfs-range` for a plain file), else the USA dump's."""
    rom = os.environ.get("ROM")
    if rom is None:
        return "0x2fd800:0x1c00c3f0"
    build = os.environ.get("BUILD", os.path.join(ROOT, "build"))
    m = ss.ROM_RANGE.search(ss.with_range(rom, build))
    if m is None:
        die("ROM=%s has no range and romtool could not give one" % rom)
    return m.group(0)[1:]


def cmd_push(state, name):
    if not re.fullmatch(r"[A-Za-z0-9_-]+", name):
        die("name %r: letters, digits, _ and - only" % name)
    if not os.path.isfile(os.path.join(state, "guest.bin")) or \
            not os.path.isfile(os.path.join(state, "renderer.bin")):
        die("%s holds no guest.bin and renderer.bin: make it first" % state)
    target = "files/states/" + name
    if adb("shell", "run-as", APP, "ls", target, check=False).returncode == 0:
        die("the app already holds %s: choose another name (nothing is removed on the device)"
            % target)
    stage = STAGE + name
    if adb("shell", "ls", stage, check=False).returncode == 0:
        die("%s exists on the device: choose another name" % stage)
    adb("shell", "mkdir", "-p", stage)
    adb("push", state + "/.", stage + "/")
    adb("shell", "run-as", APP, "sh", "-c",
        "'mkdir -p files/states && cp -r %s %s && chmod -R go-rwx %s'" % (stage, target, target))
    print("room-state: pushed to %s; start it with:" % target)
    print("%s shell am start -S -n %s/.Main --es image code.elf --es romfs "
          "oot3d.cci:%s --es save %s --es state %s --ei frames 2000000"
          % (ADB, APP, device_range(), name, name))


def main(argv):
    usage = __doc__.split("\n\n")[1]
    if len(argv) < 2:
        die(usage)
    cmd, a = argv[1], argv[2:]
    if cmd == "make" and len(a) >= 2:
        entrance = scene = age = time = None
        reset, elf = False, os.path.join(os.environ.get("BUILD", os.path.join(ROOT, "build")),
                                         "import/code.elf")
        rest = a[2:]
        while rest:
            o = rest[0]
            if o == "--reset-scene":
                reset, rest = True, rest[1:]
                continue
            if len(rest) < 2:
                die(usage)
            v = rest[1]
            if o == "--entrance" and v.isdigit():
                entrance = int(v)
            elif o == "--scene" and v.isdigit():
                scene = int(v)
            elif o == "--age":
                age = v
            elif o == "--time":
                time = v
            elif o == "--elf":
                elf = v
            else:
                die(usage)
            rest = rest[2:]
        if (entrance is None) == (scene is None):
            die("give one of --entrance and --scene")
        cmd_make(a[0], a[1], entrance, scene, ss.parse_variant(age, time), reset, elf)
    elif cmd == "push" and len(a) == 2:
        cmd_push(a[0], a[1])
    else:
        die(usage)


if __name__ == "__main__":
    main(sys.argv)
