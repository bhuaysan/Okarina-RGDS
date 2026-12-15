#!/usr/bin/env python3
"""tools/room-state.py on a synthetic ELF and a synthetic savestate (no ROM bytes).

  python3 tests/tools/room-state-check.py <work dir>

The ELF: the literal pools tools/scene-sweep.py checks and an entrance table of three groups:
0-3 scene 5, 4-7 scene 9 (but entrance 7, the adult/night slot of 4, scene 7), 8-11 scene 7.
The base state (child, day): SAVE's pages with every 28-byte scene record filled, the play state
(found by its two entries), a HID record with a script, buttons and a gyroscope tail, two
HIDANCHOR records and a SCHED record. `make` must write the entrance and the age/time, zero
exactly the record of the scene the entrance loads with the variant's setup, make the HID record
script-free (lines, cursors, anchors 0, the empty script's hash, no button) and leave its other
fields, drop the HIDANCHOR records and keep every other record, and copy renderer.bin;
`--scene` must take the first entrance whose own and setup slot name the scene (7 for scene 7
with setup 3, not 4) and refuse a scene whose entrances' setup slots load another; a HID record of another size is refused before anything is
written. `push` (a fake adb) must refuse a bad name and a name the app holds without touching the
device, and otherwise stage, copy and print the start line. ROOM_STATE names the tool (default
tools/room-state.py), for the revert experiments.
Regions (item 145): with the code.elf of the EUR or JPN build (its pools at that build's code
addresses) `make` finds the play state by that region's two words and refuses the USA's; without
a code.elf (--entrance, no reset) it reads the USA words; `push` prints the device's romfs range
from ROM (a plain file: romtool romfs-range, here a fake romtool) or the USA dump's.
Last line: `ROOM STATE CHECK: PASS <n> cases` or FAIL.
"""
import os
import shutil
import struct
import subprocess
import sys

TOOL = os.environ.get("ROOM_STATE", "tools/room-state.py")
ENTRANCES, SCENES, SAVE = 0x00543BB8, 0x00545484, 0x00587958
SEG, SEG_END = 0x00448000, 0x00588000
PLAY = 0x0871E840
RECORD = SAVE + 0xF0
EMPTY_HASH = 0xCBF29CE484222325
for _ in range(8):
    EMPTY_HASH = (EMPTY_HASH * 0x100000001B3) & (2 ** 64 - 1)

cases = 0
fails = []


def check(name, ok, detail=""):
    global cases
    cases += 1
    if not ok:
        fails.append(name + (": " + detail if detail else ""))


def tool(*args, env=None):
    r = subprocess.run([sys.executable, TOOL, *args], capture_output=True, text=True,
                       env={**os.environ, **(env or {})})
    return r.returncode, r.stdout, r.stderr


def make_elf(path, entries, delta=0):
    body = bytearray(SEG_END - SEG)
    pools = {0x00448FA4: ENTRANCES, 0x00448FA8: SCENES, 0x00448F9C: SAVE,
             0x004487CC: SAVE + 0x1500, 0x004487D8: SAVE + 0x1000, 0x004487D4: 0x7AAC,
             0x00449A0C: SAVE}
    for at, value in pools.items():
        struct.pack_into("<I", body, at + delta - SEG, value)
    for i, e in enumerate(entries):
        body[ENTRANCES - SEG + 4 * i] = e
    eh = bytearray(52)
    eh[:7] = b"\x7fELF\x01\x01\x01"
    struct.pack_into("<HHIIIIIHHHHHH", eh, 16, 2, 40, 1, SEG, 52, 0, 0, 52, 32, 1, 0, 0, 0)
    ph = struct.pack("<8I", 1, 0x1000, SEG, SEG, len(body), len(body), 6, 0x1000)
    with open(path, "wb") as f:
        f.write(bytes(eh) + ph + bytes(0x1000 - 52 - 32) + bytes(body))


def rec(t, payload):
    return struct.pack("<II", t, len(payload)) + payload


def hid_payload(size=136):
    p = bytearray(range(1, size + 1))   # every byte known
    struct.pack_into("<II", p, 24, 0x0C3, 0x00400040)           # pad, cpad: held
    struct.pack_into("<IIII", p, 48, 900, 450, 2, 1)            # lines, next, anchors, anchor_next
    struct.pack_into("<Q", p, 80, 0x1122334455667788)            # the script's hash
    return bytes(p)


def make_base(work, hid=None, words=(0x0045238C, 0x0044E290)):
    st = os.path.join(work, "base.state")
    os.makedirs(st)
    save = bytearray(0x2000)                     # pages 0x587000, 0x588000
    s = SAVE - 0x587000
    for i in range(0x500 // 4):                  # scene records and around: a known pattern
        struct.pack_into("<I", save, s + 0xE0 + 4 * i, 0xA5000000 + i)
    struct.pack_into("<I", save, s + 4, 1)       # AGE child
    struct.pack_into("<H", save, s + 0xC, 0x8000)   # TIME day
    struct.pack_into("<I", save, s + 8, 0)
    struct.pack_into("<H", save, s + 0x15A4, 0xFFFF)
    struct.pack_into("<H", save, s + 0x15A0, 0xFFEF)
    play = bytearray(0x6000)
    play[0x5C00] = 1                             # AGE_NEXT child
    struct.pack_into("<II", play, 4, *words)
    blob = b"OOT3DSST" + struct.pack("<IIQ", 4, 1700, 0x1234)
    blob += rec(2, struct.pack("<I", 0x587000) + bytes(save))
    blob += rec(2, struct.pack("<I", PLAY) + bytes(play))
    blob += rec(7, bytes(range(64)))
    blob += rec(12, hid if hid is not None else hid_payload())
    blob += rec(13, struct.pack("<I", 1800)) + rec(13, struct.pack("<I", 0))
    blob += rec(0, b"")
    with open(os.path.join(st, "guest.bin"), "wb") as f:
        f.write(blob)
    with open(os.path.join(st, "meta.txt"), "w") as f:
        f.write("format 4\n")
    with open(os.path.join(work, "renderer.bin"), "wb") as f:
        f.write(b"OOT3DSRN-synthetic")
    return blob


def records(blob):
    at, out = 0x18, []
    while True:
        t, n = struct.unpack_from("<II", blob, at)
        out.append((t, blob[at + 8:at + 8 + n]))
        at += 8 + n
        if t == 0:
            return out


def mem(blob, addr, n):
    for t, p in records(blob):
        if t == 2:
            start, = struct.unpack_from("<I", p, 0)
            if start <= addr and addr + n <= start + len(p) - 4:
                return p[4 + addr - start:4 + addr - start + n]
    return None


def read(path):
    with open(path, "rb") as f:
        return f.read()


def main():
    work = sys.argv[1]
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    entries = [5] * 4 + [9, 9, 9, 7] + [7] * 4
    entries += [111] * (1585 - len(entries))
    elf = os.path.join(work, "code.elf")
    make_elf(elf, entries)
    base = make_base(work)

    # --- make --entrance with a variant and --reset-scene ---
    out = os.path.join(work, "a.state")
    code, so, se = tool("make", work, out, "--entrance", "8", "--age", "adult", "--time", "night",
                        "--reset-scene", "--elf", elf)
    check("make exit", code == 0, se)
    check("make names entrance, setup 3, scene 7", "entrance 8, setup 3, scene 7," in so, so)
    b = read(os.path.join(out, "guest.bin"))
    check("the entrance and the trigger", mem(b, PLAY + 0x5C32, 2) == struct.pack("<h", 8) and
          mem(b, PLAY + 0x5C2D, 1) == bytes([20]))
    check("adult: AGE_NEXT 0, AGE left to the scene change", mem(b, PLAY + 0x5C00, 1) == bytes(1) and
          mem(b, SAVE + 4, 4) == mem(base, SAVE + 4, 4))
    check("scene 7's record zeroed", mem(b, RECORD + 28 * 7, 28) == bytes(28))
    check("records 6 and 8 and the rest of SAVE as they were",
          mem(b, SAVE + 0x14, 0xDC + 28 * 7) == mem(base, SAVE + 0x14, 0xDC + 28 * 7) and
          mem(b, RECORD + 28 * 8, 0x400) == mem(base, RECORD + 28 * 8, 0x400) and
          mem(b, SAVE + 0x15A0, 8) == mem(base, SAVE + 0x15A0, 8))
    rb, ra = records(b), records(base)
    hb = [p for t, p in rb if t == 12]
    check("one HID record of 136 bytes", len(hb) == 1 and len(hb[0]) == 136)
    h = hb[0] if hb else bytes(136)
    check("HID: no button, no circle pad", struct.unpack_from("<II", h, 24) == (0, 0))
    check("HID: no script lines, cursor, anchors", struct.unpack_from("<IIII", h, 48) == (0, 0, 0, 0))
    check("HID: the empty script's hash", struct.unpack_from("<Q", h, 80)[0] == EMPTY_HASH,
          hex(struct.unpack_from("<Q", h, 80)[0]))
    orig = hid_payload()
    check("HID: every other field as it was", h[:24] == orig[:24] and h[32:48] == orig[32:48] and
          h[64:80] == orig[64:80] and h[88:] == orig[88:])
    check("no HIDANCHOR record left", not any(t == 13 for t, _ in rb))
    check("SCHED and the other records kept", [p for t, p in rb if t == 7] ==
          [p for t, p in ra if t == 7] and [t for t, _ in rb] == [2, 2, 7, 12, 0])
    check("renderer.bin copied", read(os.path.join(out, "renderer.bin")) == b"OOT3DSRN-synthetic")
    check("the base state unchanged", read(os.path.join(work, "base.state", "guest.bin")) == base)

    # --- without --reset-scene: the records stay ---
    out2 = os.path.join(work, "b.state")
    code, so, se = tool("make", work, out2, "--entrance", "0", "--elf", elf)
    b2 = read(os.path.join(out2, "guest.bin")) if code == 0 else b""
    check("no reset: SAVE unchanged", code == 0 and
          mem(b2, 0x587000, 0x2000) == mem(base, 0x587000, 0x2000), se)

    # --- --scene ---
    out3 = os.path.join(work, "c.state")
    code, so, se = tool("make", work, out3, "--scene", "7", "--age", "adult", "--time", "night",
                        "--elf", elf)
    check("--scene 7, setup 3: entrance 7 (scene 7 at 7 and 10), not 4", code == 0 and
          "entrance 7, setup 3, scene 7" in so, so + se)
    code, so, se = tool("make", work, os.path.join(work, "d.state"), "--scene", "9", "--age",
                        "adult", "--time", "night", "--elf", elf)
    check("--scene 9 whose setup 3 loads scene 7 refused", code == 2 and "not 9" in se and
          not os.path.exists(os.path.join(work, "d.state")), se)
    code, so, se = tool("make", work, os.path.join(work, "e.state"), "--scene", "12", "--elf", elf)
    check("a scene no entrance names refused", code == 2 and "no entrance" in se, se)
    code, so, se = tool("make", work, os.path.join(work, "f.state"), "--entrance", "1",
                        "--scene", "5", "--elf", elf)
    check("--entrance with --scene refused", code == 2, se)

    # --- a HID record of another size ---
    w2 = os.path.join(work, "w2")
    os.makedirs(w2)
    make_base(w2, hid=hid_payload(88))
    code, so, se = tool("make", w2, os.path.join(w2, "g.state"), "--entrance", "8", "--elf", elf)
    check("a HID record of 88 bytes refused, nothing made", code == 2 and "88 bytes" in se and
          not os.path.exists(os.path.join(w2, "g.state")), se)

    # --- push, with a fake adb ---
    log = os.path.join(work, "adb.log")
    fake = os.path.join(work, "adb")
    with open(fake, "w") as f:
        f.write('#!/bin/sh\necho "$*" >> "%s"\n'
                'case "$*" in *"ls files/states/held"*) exit 0;; *" ls "*) exit 1;; esac\n'
                'exit 0\n' % log)
    os.chmod(fake, 0o755)
    env = {"ADB": fake}
    code, so, se = tool("push", out, "x/y", env=env)
    check("push: a name with / refused, adb not called", code == 2 and not os.path.exists(log), se)
    code, so, se = tool("push", out, "held", env=env)
    calls = read(log).decode().splitlines() if os.path.exists(log) else []
    check("push: a name the app holds refused after one look", code == 2 and "already" in se and
          len(calls) == 1, "%s %s" % (se, calls))
    os.remove(log)
    code, so, se = tool("push", out, "boss", env=env)
    calls = read(log).decode().splitlines() if os.path.exists(log) else []
    check("push: looks, stages, copies with run-as, prints the start line", code == 0 and
          any(c.startswith("push ") and c.endswith("/data/local/tmp/oot3ds/boss/") for c in calls) and
          any("cp -r /data/local/tmp/oot3ds/boss files/states/boss" in c for c in calls) and
          not any("rm " in c for c in calls) and "--es state boss" in so, "%s %s" % (calls, so))

    # --- push prints the device's romfs range: ROM's own, else the USA dump's ---
    check("push: without ROM the start line carries the USA range", "oot3d.cci:0x2fd800:0x1c00c3f0 " in so, so)
    os.remove(log)
    fake_rt = os.path.join(work, "romtool")
    with open(fake_rt, "w") as f:
        f.write('#!/bin/sh\necho "$2:0x2fe000:0x1bb4a370"\n')
    os.chmod(fake_rt, 0o755)
    plain = os.path.join(work, "plain.3ds")
    with open(plain, "wb") as f:
        f.write(b"x")
    code, so, se = tool("push", out, "jpn1", env={**env, "ROM": plain, "BUILD": work})
    check("push: a plain ROM gives the range romtool prints", code == 0 and
          "oot3d.cci:0x2fe000:0x1bb4a370 " in so, so + se)
    os.remove(log)
    code, so, se = tool("push", out, "eur1", env={**env, "ROM": plain + ":0x2fd800:0x1c57afc0"})
    check("push: a ROM with a range keeps it", code == 0 and "oot3d.cci:0x2fd800:0x1c57afc0 " in so, so + se)

    # --- regions: make follows the image's region ---
    for name, d in (("eur", 32), ("jpn", -40)):
        rw = os.path.join(work, "r-" + name)
        os.makedirs(rw)
        relf = os.path.join(rw, "code.elf")
        make_elf(relf, entries, d)
        make_base(rw, words=(0x0045238C + d, 0x0044E290 + d))
        o = os.path.join(rw, "o.state")
        code, so, se = tool("make", rw, o, "--entrance", "8", "--elf", relf)
        b = read(os.path.join(o, "guest.bin")) if code == 0 else b""
        check("regions: make with the %s image finds its play state" % name.upper(), code == 0 and
              mem(b, PLAY + 0x5C32, 2) == struct.pack("<h", 8), se)
        usw = os.path.join(work, "r-" + name + "-us")
        os.makedirs(usw)
        make_base(usw)
        code, so, se = tool("make", usw, os.path.join(usw, "o.state"), "--entrance", "8", "--elf", relf)
        check("regions: the %s image refuses a state with the USA words" % name.upper(),
              code == 2 and "0 play states" in se, se)

    for f in fails:
        print("FAIL: " + f)
    print("ROOM STATE CHECK: %s %d cases" % ("FAIL" if fails else "PASS", cases))
    sys.exit(1 if fails else 0)


main()
