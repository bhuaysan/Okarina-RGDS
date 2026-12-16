#!/usr/bin/env python3
"""tools/scene-sweep.py on a synthetic ELF and a synthetic savestate (no ROM bytes).

  python3 tests/tools/scene-sweep-check.py <work dir>

The ELF: one PT_LOAD segment holding the three literal pools the tool checks, an entrance table
(4-byte entries, byte 0 a signed scene number) and nothing else. `entrances` must list each
scene's first entrance and count, skip a scene number outside the scene table and a negative one,
and refuse an image whose pool names another table. The state: a guest.bin header, two PAGES
runs and END. `find-play` must name the one P with P+4/P+8 the play's two entries; `patch` must
write the s16 entrance at P+0x5C32 and 20 at P+0x5C2D inside a stored run, leave every other byte
as it was, and give a page the state did not store a PAGES record of its own (read back by
`peek`); `report` must group rows by their STOP line without its frame number and count LOST
rows; `classify` (imported) must read a row as END / END / yes only on each part's own evidence;
a grotto's entrance must also fill return place 1 with Link's place in the base, no other one;
`patch` must refuse to overwrite its source or a dir that is not a state; `patch --age/--time` must
write AGE_NEXT, TIME and NIGHT with the values of each option (NIGHT by the day range's
edges) and nothing else, and refuse a bad option value; `variant_label`/`variant_blockers` and the
report's variant line read the 7-column rows, a 5-column row still reads; a row's scene is the scene byte of
ENTRANCES[entrance + setup] (the end state's setup, else the expected one) and `first_entrances` takes it too.
The cutscene setups (item 149): `patch --cutscene N` writes 0xFFF0 + N to NEXT_CUTSCENE and
nothing else, refuses 13 and numbers past 15; `cutscene_setups` reads a synthetic scene file's
alternate-header list up to its first entry that is no header; `scene_exits` reads the exit lists
(code 0x13) of the main and alternate headers, `group_starts` adds the table's run starts and its
spawn-byte changes (`entrance_spawns`), and
`cutscene_units` picks only group-first entrances whose group (up to the next such entrance) covers
the setup; `scene_files` takes scenes 0..13 from the dungeon table the MQ byte
names; a cutscene row names the setup it asked for and `report` marks its place `@<setup>`.
`run --random SEED` (item 149, step 2): the script depends on (seed, scene, entrance, setup) alone
and holds no START, SELECT or HOME; `script_hash` gives what a real state stored for
docs/input/load-file1.input; `with_script` rewrites only the HID record's script fields and drops
HIDANCHOR; `run_one` hands the guest the run's own script and a state whose HID record is its.
`spawn` (item 149, step 3): `actor_profiles` reads the actor table (profile id and object) and
`spawnable` leaves out Link's; the actor lists, Link's position, the object slots and the free page
of the host's end state are read as the game keeps them; `spawn_writes` makes the entry (Link + 80
in x, params 0), the count 1 and the list pointer and changes nothing else; `spawn_present` reads
`pending` when the count is still set, `yes` only when the actors of the id outnumber the host's
own; `cover` picks the hosts greedily; `spawn_one` / `host_pass` hand the guest the patched state
(frames from the state's own frame) and cache the host pass; `spawn-report` groups aborts by pc.
Item 154: `zsi_headers` / `zsi_lists` / `places` read a synthetic file's actor (params at +14) and
object lists in its main and alternate headers; `retry_params` takes the most frequent other
params; `spawn_writes` puts params at +14; `object_writes` puts -object into the slot at the count
and nothing else, none when 19 slots are full or the object is there; `host_stage(obj)` hands the
guest that state and keeps it only when the slot reads loaded; `spawn-report` prints the abort
group's class (SPAWN_VERDICTS' over the row's) and the object route's ids.
Regions (item 145, docs/spikes/S38-regions.md): the USA, EUR and JPN builds hold the same data
addresses and move their code in bands. `to_region` / `to_us` translate a code address by the
band table (S38's facts, a band gap is None); the region is told by the image's literal pools
(`entrances` on an ELF whose pools sit at the EUR / JPN addresses works, a mix of two regions'
pools is refused, a pool word the band table has no place for is refused); `find-play <state>
<code.elf>` looks for the play state's two code words of that image's region; a logged pc is
taken to the USA pc for SPAWN_VERDICTS and GAME_OWN; ROM without a range gets it from
`romtool romfs-range` (env_paths, tools/rom-range.sh, a fake romtool here) and IMAGE names
another code.elf; the shell tools that take ROM (state-same, route-compare, golden-check,
recording) run tools/rom-range.sh on it; tests/rom/run.sh reads the region from the ROM's
product code, takes `# expect-<region>:` lines and skips `# us-only:` checks outside USA.
SCENE_SWEEP names the tool (default tools/scene-sweep.py), for the revert experiments.
Last line: `SCENE SWEEP CHECK: PASS <n> cases` or FAIL.
"""
import importlib.util
import os
import shutil
import struct
import subprocess
import sys

TOOL = os.environ.get("SCENE_SWEEP", "tools/scene-sweep.py")
ENTRANCES, SCENES, SAVE = 0x00543BB8, 0x00545484, 0x00587958
SEG = 0x00448000            # one segment from the pools to past SAVE
SEG_END = 0x00588000
PAGE = 0x1000

cases = 0
fails = []


def check(name, ok, detail=""):
    global cases
    cases += 1
    if not ok:
        fails.append(name + (": " + detail if detail else ""))


def tool(*args):
    r = subprocess.run([sys.executable, TOOL, *args], capture_output=True, text=True)
    return r.returncode, r.stdout, r.stderr


def make_elf(path, pools, entries, seg=SEG, data=()):
    body = bytearray(SEG_END - seg)
    for at, value in pools.items():
        struct.pack_into("<I", body, at - seg, value)
    for i, e in enumerate(entries):
        body[ENTRANCES - seg + 4 * i:ENTRANCES - seg + 4 * i + 4] = e
    for at, b in data:
        body[at - seg:at - seg + len(b)] = b
    eh = bytearray(52)
    eh[:7] = b"\x7fELF\x01\x01\x01"
    struct.pack_into("<HHIIIIIHHHHHH", eh, 16, 2, 40, 1, seg, 52, 0, 0, 52, 32, 1, 0, 0, 0)
    ph = struct.pack("<8I", 1, 0x1000, seg, seg, len(body), len(body), 6, 0x1000)
    with open(path, "wb") as f:
        f.write(bytes(eh) + ph + bytes(0x1000 - 52 - 32) + bytes(body))


def pages_rec(addr, data):
    return struct.pack("<III", 2, 4 + len(data), addr) + data


def make_state(d, runs):
    os.makedirs(d)
    blob = b"OOT3DSST" + struct.pack("<IIQ", 4, 16200, 0x1234)
    for addr, data in runs:
        blob += pages_rec(addr, data)
    blob += struct.pack("<II", 0, 0)
    with open(os.path.join(d, "guest.bin"), "wb") as f:
        f.write(blob)
    with open(os.path.join(d, "meta.txt"), "w") as f:
        f.write("format 4\n")


def zsi(cmds, lst, entries, headers):
    """A synthetic scene file: 0x10 header bytes, the main header's commands (code, u32), the
    alternate headers at their offsets (each a command list), the list at `lst`, its entries, then
    a path the way the room list follows it. Offsets are from the file's 0x10."""
    d = bytearray(0x10 + lst + 4 * len(entries)) + b"rom:/scene/x_0_info.zsi\0"
    at = 0x10
    for code, v in cmds:
        struct.pack_into("<BxxxI", d, at, code, v)
        at += 8
    for off, hc in headers.items():
        for i, (code, v) in enumerate(hc):
            struct.pack_into("<BxxxI", d, 0x10 + off + 8 * i, code, v)
    for i, v in enumerate(entries):
        struct.pack_into("<I", d, 0x10 + lst + 4 * i, v)
    return bytes(d)


def cutscene_checks(work, mod, st, play, heap, pools, blob_of):
    # --- patch --cutscene N: 0xFFF0 + N in NEXT_CUTSCENE (SAVE + 0x15A0, a halfword), nothing else ---
    nc = SAVE + 0x15A0
    for n, want in (("0", 0xFFF0), ("3", 0xFFF3), ("0xf", 0xFFFF), ("12", 0xFFFC)):
        out_d = os.path.join(work, "cs%s.state" % n)
        code, out, err = tool("patch", st, out_d, "0x%x" % play, "361", "--cutscene", n)
        got = mod.peek_blob(blob_of(out_d), nc & ~0xFFF, PAGE) if code == 0 else b""
        exp = bytearray(PAGE)
        struct.pack_into("<H", exp, nc % PAGE, want)
        check("patch --cutscene %s writes 0x%04x to NEXT_CUTSCENE" % (n, want),
              code == 0 and got == bytes(exp), err + got[nc % PAGE:nc % PAGE + 2].hex())
        if code != 0:
            continue
        p0 = mod.peek_blob(blob_of(out_d), 0x00587000, PAGE)
        pp = mod.peek_blob(blob_of(out_d), play, 0x6000)
        wp = bytearray(heap[:0x6000])
        wp[0x5C2D] = 20
        wp[0x5C32:0x5C34] = struct.pack("<h", 361)
        check("patch --cutscene %s: SAVE word 0 page and play state as without it" % n,
              p0 == mod.peek_blob(blob_of(st), 0x00587000, PAGE) and pp == bytes(wp))
    for i, n in enumerate(("13", "16", "-1", "x", "")):
        out_d = os.path.join(work, "csbad%d.state" % i)
        code, out, err = tool("patch", st, out_d, "0x%x" % play, "361", "--cutscene", n)
        check("patch --cutscene %r refused, nothing written" % n,
              code == 2 and not os.path.exists(out_d), err)
    lab = getattr(mod, "variant_label")
    try:
        got = lab(blob_of(st), (1, 0x8000), 3)
    except TypeError as e:
        got = str(e)
    check("variant label with a cutscene", got == "child/day cutscene 3 setup 7", got)
    try:
        ok = mod.variant_setup(blob_of(st), (0, 0), 0)[2] == 4 and \
            mod.variant_setup(blob_of(st), (None, None), 15)[2] == 19
    except TypeError:
        ok = False
    check("variant_setup with a cutscene: 4 + its number", ok)

    # --- cutscene_setups: the alternate-header list (code 0x18) of a scene file ---
    cs = getattr(mod, "cutscene_setups", lambda d: None)
    hdr = [(0x14, 0)]
    heads = {0x40: hdr, 0x48: [(3, 0), (0x14, 0)], 0x58: hdr, 0x60: hdr, 0x68: hdr}
    main_cmds = [(1, 0), (0x18, 0x70), (0x14, 0)]
    # k: 1 0x40, 2 0, 3 0, 4 0x48, 5 0, 6 0x58, 7 a path's word (the list's end), 8 0x60
    d = zsi(main_cmds, 0x70, [0x40, 0, 0, 0x48, 0, 0x58, 0x3A6D6F72, 0x60], heads)
    check("cutscene_setups: headers 4 and 6, the list ends at the first non-header",
          cs(d) == [4, 6], str(cs(d)))
    d = zsi(main_cmds, 0x70, [0x40, 0, 0, 0x48, 0x42, 0x58], heads)
    check("cutscene_setups: an unaligned offset ends the list", cs(d) == [4], str(cs(d)))
    d = zsi(main_cmds, 0x70, [0x40, 0, 0, 0x48, 0x70, 0x58], heads)
    check("cutscene_setups: an offset at the list ends it", cs(d) == [4], str(cs(d)))
    d = zsi(main_cmds, 0x70, [0, 0, 0, 0x48, 0x60], {0x48: hdr, 0x60: [(3, 0), (1, 0)]})
    check("cutscene_setups: a header that does not reach 0x14 before the list ends it",
          cs(d) == [4], str(cs(d)))
    d = zsi(main_cmds, 0x70, [0, 0, 0, 0x48, 0x50], {0x48: hdr, 0x50: [(0x18, 0), (0x14, 0)]})
    check("cutscene_setups: a header holding a list command ends it", cs(d) == [4], str(cs(d)))
    many = {0x10 + 8 * i: hdr for i in range(24)}
    d = zsi([(1, 0), (0x18, 0x100), (0x14, 0)], 0x100, [0x10 + 8 * i for i in range(22)], many)
    check("cutscene_setups: setups 4..19 at most, cutscene 13 (setup 17) never",
          cs(d) == [k for k in range(4, 20) if k != 17], str(cs(d)))
    d = zsi([(1, 0), (0x14, 0), (0x18, 0x70)], 0x70, [0, 0, 0, 0x48], {0x48: hdr})
    check("cutscene_setups: no list command before 0x14, no setups", cs(d) == [], str(cs(d)))

    # --- cutscene_units: the entrances whose run ENTRANCES[e .. e + k] names the scene ---
    table = [(i, 9) for i in range(40)]
    for i in range(10, 17):
        table[i] = (i, 5)
    table[30], table[34] = (30, 5), (34, 5)   # 30 and 30 + 4 name it, 31..33 do not
    cu = getattr(mod, "cutscene_units", lambda *a: (None, None))
    u, m = cu(table, {5: [4, 6, 9], 9: []}, [5, 9], False, {10, 30})
    check("cutscene_units: the first group-first entrance per setup, a setup no group covers named",
          u == [(10, 4), (10, 6)] and m == [(5, 9)], str((u, m)))
    u, m = cu(table, {5: [4, 6]}, [5], True, {11, 12})
    check("cutscene_units: a group ends at the next group-first entrance (10 reaches neither)",
          u == [(12, 4)] and m == [(5, 6)], str((u, m)))
    u, m = cu(table, {5: [1]}, [5], True, {10, 12, 14})
    check("cutscene_units --every: every group-first entrance whose group covers the setup",
          u == [(10, 1), (12, 1), (14, 1)] and m == [], str((u, m)))
    u, m = cu(table, {5: [1]}, [5], False, {10, 12, 14})
    check("cutscene_units: without --every the first only", u == [(10, 1)], str(u))
    u, m = cu(table, {5: [1]}, [5], True, {30})
    check("cutscene_units: an entrance inside the run that starts no group is never picked",
          u == [] and m == [(5, 1)], str((u, m)))

    # --- group_starts: the run starts of the table and the entrances an exit list names ---
    gs = getattr(mod, "group_starts", lambda *a: None)
    got = gs(table, {12, 40, -1, 35}, [0] * 40)
    check("group_starts: run starts, exit-list entrances inside the table, nothing else",
          got == {0, 10, 17, 30, 31, 34, 35, 12}, str(sorted(got or [])))
    # round 281: a change of the spawn byte inside a run of one scene starts a group (an exit
    # list need not name it), so a cutscene setup past it is not reached from the group before
    spawns = [0] * 40
    spawns[14:17] = [3, 3, 3]
    got = gs(table, set(), spawns)
    check("group_starts: a spawn-byte change inside a run starts a group",
          got == {0, 10, 14, 17, 30, 31, 34, 35}, str(sorted(got or [])))
    u, m = cu(table, {5: [4, 2]}, [5], True, got)
    check("cutscene_units: a group ends where the spawn byte changes (10 reaches 2, not 4; 14 its own 2)",
          u == [(10, 2), (14, 2)] and m == [(5, 4)], str((u, m)))

    # --- scene_exits: the exit lists (code 0x13) of the main and the alternate headers ---
    se = getattr(mod, "scene_exits", lambda d, n: None)
    main = [(0x13, 0x60), (1, 0x68), (0x18, 0x90), (0x14, 0)]
    d = bytearray(zsi(main, 0x90, [0x40], {0x40: [(0x13, 0x78), (1, 0x7C), (0x14, 0)]}))
    for off, vals in ((0x60, [7, 3000, 9, 1]), (0x78, [11, 5000])):
        for i, v in enumerate(vals):
            struct.pack_into("<H", d, 0x10 + off + 2 * i, v)
    check("scene_exits: both headers' lists, each up to the next offset, values below the count",
          se(bytes(d), 1585) == {1, 7, 9, 11}, str(se(bytes(d), 1585)))
    check("scene_exits: a value at or past the entrance count is left out",
          se(bytes(d), 10) == {1, 7, 9}, str(se(bytes(d), 10)))

    # --- scene_files: scenes 0..13 from the dungeon table the MQ byte picks ---
    seg = 0x002E4000
    scp = {**pools, 0x002EAFE4: 0x004DC400, 0x002EAFE8: 0x004DCBA8, 0x002EAFEC: 0x7A8,
           0x002EAFF0: SCENES, 0x002EAFE0: SAVE, 0x002E4E8C: 0x0053CC84,
           0x0053CC84 + 4 * 0x18: 0x00378FF8, 0x00379170: SAVE + 0x1000, 0x004487D0: 0xFFEF,
           0x004487DC: 0xFFF0}
    names = [(0x004DC400, b"rom:/scene/n0_info.zsi\0"),
             (0x004DC400 + 0x8C * 13, b"rom:/scene/n13_info.zsi\0"),
             (0x004DCBA8, b"rom:/scene/q0_info.zsi\0"),
             (SCENES, b"rom:/scene/static0\0"),
             (SCENES + 0x8C * 20, b"rom:/scene/s20_info.zsi\0")]
    elf3 = os.path.join(work, "files.elf")
    make_elf(elf3, scp, [bytes(4)] * 4, seg, names)
    sfn = getattr(mod, "scene_files", lambda e, m: None)
    sf = sfn(mod.Elf(elf3), 0)
    check("scene_files: dungeon table, then the scene table, no unnamed scene",
          sf == {0: "/scene/n0_info.zsi", 13: "/scene/n13_info.zsi", 20: "/scene/s20_info.zsi"},
          str(sf))
    sf = sfn(mod.Elf(elf3), 1)
    check("scene_files: the MQ table when the MQ byte is set",
          sf == {0: "/scene/q0_info.zsi", 20: "/scene/s20_info.zsi"}, str(sf))
    files = {"/scene/n0_info.zsi": zsi(main_cmds, 0x70, [0x40, 0, 0, 0x48], heads),
             "/scene/s20_info.zsi": zsi([(0x14, 0)], 0x8, [], {})}
    sc = getattr(mod, "scene_cutscenes", lambda *a: None)(mod.Elf(elf3), 0, files.get)
    check("scene_cutscenes: each scene file's setups, a missing file left out",
          sc == {0: [4], 20: []}, str(sc))
    make_elf(elf3, {**scp, 0x002E4E8C: 0x0053CC88}, [bytes(4)] * 4, seg, names)
    try:
        sfn(mod.Elf(elf3), 0)
        check("scene_files: another image refused", False)
    except SystemExit:
        check("scene_files: another image refused", True)

    # --- a cutscene row names the setup it asked for; report marks it @<setup> ---
    e2 = [bytes([10 + i, 0, 0, 0]) for i in range(12)] + [bytes([111, 0, 0, 0])] * 1573
    elf2 = os.path.join(work, "setup2.elf")
    make_elf(elf2, pools, e2)
    t2 = mod.entrance_table(mod.Elf(elf2))
    meta = {"setup": 6, "table": t2, "label": "adult/day cutscene 2 setup 6", "cutscene": 2}
    row = mod.row_of(meta, 1, "END", "END", "LOST", "setup=3 age=0 time=0x8000")
    check("row: a cutscene's row names its own setup, not the end state's", row == (
        "17", "1", "END", "END", "LOST", "adult/day cutscene 2 setup 6",
        "setup=3 age=0 time=0x8000", "6"), str(row))

    # --- GAME_OWN (round 275): scene 89's setups 5 and 6 with the result the game's own overflow
    # gives read `game-own (...)`; another result, setup or scene stays as the run gave it ---
    e89 = [bytes([89, 0, 0, 0])] * 12 + [bytes([90, 0, 0, 0])] * 1573
    elf89 = os.path.join(work, "scene89.elf")
    make_elf(elf89, pools, e89)
    t89 = mod.entrance_table(mod.Elf(elf89))
    e89[5] = bytes([89, 6, 0, 0])
    elfsp = os.path.join(work, "spawns.elf")
    make_elf(elfsp, pools, e89)
    sp = getattr(mod, "entrance_spawns", lambda *a: None)(mod.Elf(elfsp))
    check("entrance_spawns: byte 1 of each entry, one per entrance",
          sp is not None and len(sp) == len(t89) and sp[5] == 6 and set(sp[:5] + sp[6:]) == {0},
          str(sp and sp[:8]))
    hang, abort = "exit 137", ("guest: STOP data abort at pc 0x00478340 (guest code), address "
                               "0x0000000f, lr 0x00358320, thread slot 0 (SIGSEGV)")

    def g89(setup, g, entrance=1):
        m = {"setup": setup, "table": t89, "label": "adult/day cutscene %d setup %d" %
             (setup - 4, setup), "cutscene": setup - 4}
        return mod.row_of(m, entrance, g, "END", "-", "-")[2]
    got = g89(6, hang)
    check("game-own: 89 setup 6 exit 137", got.startswith("game-own (exit 137): ") and
          "0x002BB57C" in got, got)
    got = g89(5, abort)
    check("game-own: 89 setup 5 data abort at 0x00478340",
          got.startswith("game-own (" + abort + "): "), got)
    check("game-own: 89 setup 6 with another result stays", g89(6, "END") == "END")
    check("game-own: 89 setup 5 with another pc stays",
          g89(5, "guest: STOP data abort at pc 0x00256c4c") ==
          "guest: STOP data abort at pc 0x00256c4c")
    check("game-own: 89 setup 4 exit 137 stays", g89(4, hang) == hang)
    check("game-own: another scene's setup 6 exit 137 stays", g89(6, hang, entrance=7) == hang)
    # scene 99's setups 4 (child), 5 and 8 (adult) with their pcs read `game-own (...)`; another
    # pc or END stays
    e99 = [bytes([99, 0, 0, 0])] * 12 + [bytes([90, 0, 0, 0])] * 1573
    elf99 = os.path.join(work, "scene99.elf")
    make_elf(elf99, pools, e99)
    t99 = mod.entrance_table(mod.Elf(elf99))

    def g99(setup, g):
        m = {"setup": setup, "table": t99, "label": "child/day cutscene %d setup %d" %
             (setup - 4, setup), "cutscene": setup - 4}
        return mod.row_of(m, 1, g, "END", "-", "-")[2]

    def ab(pc):
        return ("guest: STOP data abort at pc %s (guest code), address 0x00000030, lr 0x00461794, "
                "thread slot 0 (SIGSEGV)" % pc)
    for setup, pc, word in ((4, "0x0024af54", "Link + 0x12B8"), (5, "0x003513f4", "object 26"),
                            (8, "0x0011800c", "actor 318")):
        got = g99(setup, ab(pc))
        check("game-own: 99 setup %d data abort at %s" % (setup, pc),
              got.startswith("game-own (" + ab(pc) + "): ") and word in got, got)
    check("game-own: 99 setup 5 END stays", g99(5, "END") == "END")
    check("game-own: 99 setup 4 with setup 5's pc stays",
          g99(4, ab("0x003513f4")) == ab("0x003513f4"))
    check("game-own: 99 setup 6 data abort stays", g99(6, ab("0x0011800c")) == ab("0x0011800c"))
    rc = os.path.join(work, "report-cutscene")
    os.makedirs(rc)
    with open(os.path.join(rc, "sweep.tsv"), "w") as fh:
        fh.write("17\t1\tEND\tpica: STOP Q frame 3\tyes\tadult/day cutscene 2 setup 6\t"
                 "setup=6 age=0 time=0x8000\t6\n"
                 "13\t1\tEND\tpica: STOP Q frame 4\tyes\tadult/day setup 2\t"
                 "setup=2 age=0 time=0x8000\t2\n")
    code, out, err = tool("report", rc)
    check("report: a cutscene row's place carries @<setup>, a setup 0-3 row none",
          code == 0 and "pica\tpica: STOP Q\t2\t17/1@6 13/1" in out.splitlines() and
          "variant\tadult/day cutscene 2 setup 6\tas-expected 1\tother 0\t" in out.splitlines(),
          out + err)


def random_checks(work, mod, elf, play, heap):
    """run --random <seed> (item 149, step 2): the script is a function of (seed, scene, entrance,
    setup) alone, playful (circle pad held, A/B pressed, never START, SELECT or HOME), the HID
    record of the run's state is that of a run of that script, and run_one hands that script and
    that state to the guest."""
    rs = getattr(mod, "random_script", None)
    if rs is None:
        check("random_script exists", False)
        return
    a = rs(1, 85, 235, 3, 1730, 3500)
    check("random: the same key gives the same script", a == rs(1, 85, 235, 3, 1730, 3500))
    for what, other in (("seed", rs(2, 85, 235, 3, 1730, 3500)),
                        ("scene", rs(1, 86, 235, 3, 1730, 3500)),
                        ("entrance", rs(1, 85, 236, 3, 1730, 3500)),
                        ("setup", rs(1, 85, 235, 2, 1730, 3500))):
        check("random: another %s gives another script" % what,
              other.split("\n")[1:] != a.split("\n")[1:])
    # The key is the script's, not its frames': from another base frame the same input, shifted.
    shift = [l.split(" ", 1) for l in rs(1, 85, 235, 3, 30, 1800).split("\n")[1:] if l]
    check("random: the base frame only shifts the lines",
          [(str(int(f) + 1700), r) for f, r in shift] ==
          [tuple(l.split(" ", 1)) for l in a.split("\n")[1:] if l])
    seen, bad, lines = set(), [], 0
    for seed in range(20):
        text = rs(seed, 85, 235, 3, 1730, 3500)
        fields = mod.script_fields(text)
        lines += len(fields)
        if fields[0][0] != 1730 or fields[-1][0] > 3500:
            bad.append("seed %d frames %d..%d" % (seed, fields[0][0], fields[-1][0]))
        for l in text.split("\n")[1:]:
            if l:
                seen.update(l.split(" ")[1].split("+"))
                seen.update(["CPAD"] if " CPAD " in l else [])
    check("random: lines in the run's frames", not bad, str(bad))
    check("random: never START, SELECT or HOME", not seen & {"START", "SELECT", "HOME"}, str(seen))
    check("random: the circle pad held and A, B, R, L pressed",
          {"CPAD", "A", "B", "R", "L", "none"} <= seen, str(seen))
    check("random: a change every few frames, not one a frame (held, not noise)",
          40 * 20 < lines < 1771 * 20 // 4, str(lines))
    # The hash of docs/input/load-file1.input as the runtime stored it: the HID record of the
    # state the 100 % base (scene-sweep base, frame 1700) saved, read back in round 258.
    with open("docs/input/load-file1.input") as f:
        h = mod.script_hash(mod.script_fields(f.read()))
    check("script_hash is the runtime's (load-file1.input's record)", h == 0xF3E88F3173449909,
          "0x%016x" % h)
    for bad_line in ("1 START+START", "1 none CPAD 157 0", "5 A\n5 B", "1 A TOUCH 1 1",
                     "@ open /x\n+1 A", "1 HOME"):
        try:
            mod.script_fields(bad_line + "\n")
            ok = False
        except SystemExit:
            ok = True
        check("script_fields refuses %r" % bad_line, ok)

    # --- a state with a HID record (StateHid, 136 bytes) and a HIDANCHOR; run_one's wiring ---
    rw = os.path.join(work, "rnd")
    os.makedirs(rw)
    hid = bytearray(range(136))
    struct.pack_into("<IIII", hid, 48, 10, 10, 1, 1)
    pages = pages_rec(play, bytes(heap[:0x6000]))
    blob = b"OOT3DSST" + struct.pack("<IIQ", 4, 1700, 0x1234) + pages
    blob += struct.pack("<II", 12, 136) + bytes(hid) + struct.pack("<III", 13, 4, 1650)
    blob += struct.pack("<II", 0, 0)
    os.makedirs(os.path.join(rw, "base.state"))
    with open(os.path.join(rw, "base.state", "guest.bin"), "wb") as f:
        f.write(blob)
    text = rs(7, 3, 2, 3, 1730, 1800)
    out = mod.with_script(blob, text)
    recs = [(t, out[o:o + n]) for t, o, n in mod.records(out)]
    hidp = [p for t, p in recs if t == 12]
    want = bytearray(hid)
    struct.pack_into("<IIII", want, 48, len(mod.script_fields(text)), 0, 0, 0)
    struct.pack_into("<Q", want, 80, mod.script_hash(mod.script_fields(text)))
    check("with_script: lines n, next 0, no anchors, the script's hash, the rest kept",
          hidp == [bytes(want)], hidp[0].hex() if hidp else "none")
    check("with_script: the HIDANCHOR record dropped, PAGES kept",
          [t for t, _ in recs] == [2, 12, 0] and recs[0][1] == pages[8:],
          str([t for t, _ in recs]))
    short = blob.replace(struct.pack("<II", 12, 136) + bytes(hid),
                         struct.pack("<II", 12, 88) + bytes(hid[:88]), 1)
    try:
        mod.with_script(short, text)
        ok = False
    except SystemExit:
        ok = True
    check("with_script refuses a HID record of another size", ok)

    calls = []

    def fake_guest(build, rom, seconds, log, *opts, script=None):
        st = opts[opts.index("--state-load") + 1]
        with open(os.path.join(st, "guest.bin"), "rb") as f:
            b = f.read()
        h = [b[o:o + n] for t, o, n in mod.records(b) if t == 12]
        with open(script) as f:
            calls.append((script, f.read(), h))
        return 4
    table = mod.entrance_table(mod.Elf(elf))
    meta = {"frame": "1700", "pica": "none", "input": "docs/input/load-file1.input",
            "variant": (None, None), "table": table, "setup": 3, "label": "adult/night setup 3"}
    real = mod.guest
    mod.guest = fake_guest
    kept = False
    try:
        mod.run_one("/nonexistent", "rom", rw, play, 2, 100, 0, dict(meta, random=7))
        kept = os.path.isfile(os.path.join(rw, "e0002", "input.random"))
        mod.run_one("/nonexistent", "rom", rw, play, 2, 100, 0, meta)
    finally:
        mod.guest = real
    scene = mod.loaded_scene(table, 2, 3)
    want = rs(7, scene, 2, 3, 1730, 1800)
    fields = mod.script_fields(want)
    got = calls[0] if calls else (None, None, None)
    check("run --random: the guest gets the run's own script, kept in its dir",
          got[0] == os.path.join(rw, "e0002", "input.random") and got[1] == want and
          kept, str(got[:1]))
    check("run --random: the state's HID record is that script's",
          got[2] is not None and len(got[2]) == 1 and
          struct.unpack_from("<II", got[2][0], 48) == (len(fields), 0) and
          struct.unpack_from("<Q", got[2][0], 80)[0] == mod.script_hash(fields), str(got[2]))
    got = calls[1] if len(calls) > 1 else (None, None, None)
    check("run without --random: the base's script and HID record",
          got[0] == "docs/input/load-file1.input" and got[2] == [bytes(hid)], str(got[:1]))
    check("random_label: the seed before the setup",
          mod.random_label("adult/night cutscene 2 setup 6", 9) ==
          "adult/night cutscene 2 random 9 setup 6" and
          mod.random_label("x setup 1", None) == "x setup 1")
    for args, msg in ((("--random", "x"), "seed"), (("--random", "1", "--frames", "30"),
                                                    "above 30")):
        code, out, err = tool("run", rw, *args)
        check("run %s refused" % " ".join(args), code == 2 and msg in err, err)


def spawn_checks(work, mod, pools):
    """Every actor spawned in a test room (item 149, step 3): the actor table read from the image,
    the spawn entry written into a host's end state, the host cover, the row's `present` and the
    wiring of spawn_one / host_pass with a fake guest."""
    sw = os.path.join(work, "spawn")
    os.makedirs(sw)
    table, prof = 0x0050CD84, 0x00520000
    data = []
    for ident, (pid, obj) in {0: (0, 1), 1: (1, 5), 3: (3, -7), 4: (9, 5), 48: (0, 2)}.items():
        data += [(table + 32 * ident + 0x14, struct.pack("<I", prof + 16 * ident)),
                 (prof + 16 * ident, struct.pack("<h", pid)),
                 (prof + 16 * ident + 8, struct.pack("<h", obj))]
    elf = os.path.join(sw, "code.elf")
    make_elf(elf, pools, [bytes([3, 0, 2, 0x41])] * 1585, data=data)
    profiles = mod.actor_profiles(mod.Elf(elf))
    check("actor_profiles: the entries with a profile pointer, its id and object",
          profiles == {0: (0, 1), 1: (1, 5), 3: (3, -7), 4: (9, 5), 48: (0, 2)}, str(profiles))
    check("spawnable: not Link (profile id 0), not a null profile",
          mod.spawnable(profiles) == [1, 3, 4], str(mod.spawnable(profiles)))

    play, top = 0x0871E840, 0x08000000 + 0x2034000

    def actor(ident, pos, nxt):
        a = bytearray(0x134)
        struct.pack_into("<h", a, 0, ident)
        struct.pack_into("<3f", a, 8, *pos)
        struct.pack_into("<I", a, 0x130, nxt)
        return bytes(a)
    mem = bytearray(0x6000)
    struct.pack_into("<I", mem, 0x208C + 0x10 + 8 * 4, play + 0x1000)    # type 4: Link
    struct.pack_into("<I", mem, 0x208C + 0x10 + 8 * 6, play + 0x1200)    # type 6: id 1, then id 3
    mem[0x1000:0x1134] = actor(0, (100.5, 20.0, -30.0), 0)
    mem[0x1200:0x1334] = actor(1, (0.0, 0.0, 0.0), play + 0x1400)
    mem[0x1400:0x1534] = actor(3, (0.0, 0.0, 0.0), 0)
    mem[0x3A58] = 3
    for k, o in enumerate((1, -7, 5)):
        struct.pack_into("<h", mem, 0x3A5C + 0x80 * k, o)

    def state(name, mem=mem, top_page=None, frame=1700):
        blob = b"OOT3DSST" + struct.pack("<IIQ", 4, frame, 0x1234)
        blob += struct.pack("<II", 1, 16) + struct.pack("<IIII", 0x08000000, 0x2034000, 1, 1)
        blob += pages_rec(play, bytes(mem))
        if top_page is not None:
            blob += pages_rec(top_page, bytes([1]) * PAGE)
        blob += struct.pack("<II", 0, 0)
        d = os.path.join(sw, name)
        os.makedirs(d)
        with open(os.path.join(d, "guest.bin"), "wb") as f:
            f.write(blob)
        return d, blob
    host, blob = state("host")
    check("actor_list / actor_counts: every list, next at +0x130",
          mod.actor_list(blob, play) == [(4, play + 0x1000, 0), (6, play + 0x1200, 1),
                                         (6, play + 0x1400, 3)] and
          mod.actor_counts(blob, play) == {0: 1, 1: 1, 3: 1})
    check("link_position: the actor of id 0", mod.link_position(blob, play) == (100.5, 20.0, -30.0))
    check("loaded_objects: the slots, a negative id by its absolute value",
          mod.loaded_objects(blob, play) == {1, 5, 7}, str(mod.loaded_objects(blob, play)))
    check("scratch_page: the highest all-zero page of the play's range",
          mod.scratch_page(blob, play) == top - PAGE, hex(mod.scratch_page(blob, play) or 0))
    _, blob2 = state("host2", top_page=top - PAGE)
    check("scratch_page: a stored page is skipped", mod.scratch_page(blob2, play) == top - 2 * PAGE)
    check("spawn_problem: none in a quiet host", mod.spawn_problem(blob, play) is None)
    for what, at, want in (("guard", 0x5C01, "guard set"), ("count", 0x5C03, "pending")):
        m = bytearray(mem)
        m[at] = 1
        _, b = state("p-" + what, mem=m)
        check("spawn_problem: %s set" % what, mod.spawn_problem(b, play) == want,
              str(mod.spawn_problem(b, play)))
    m = bytearray(mem)
    m[0x208C + 0x10 + 8 * 4:0x208C + 0x10 + 8 * 4 + 4] = bytes(4)
    _, b = state("p-link", mem=m)
    check("spawn_problem: no Link", mod.spawn_problem(b, play) == "no Link")

    writes = mod.spawn_writes(blob, play, 19)
    out = mod.patch_blob(blob, writes)
    entry = struct.unpack("<hhhhhhhH", mod.peek_blob(out, top - PAGE, 16))
    check("spawn_writes: the entry (id, Link + 80 in x, rotation 0, params 0), count 1, pointer",
          entry == (19, 180, 20, -30, 0, 0, 0, 0) and mod.peek_blob(out, play + 0x5C03, 1) == b"\x01"
          and struct.unpack("<I", mod.peek_blob(out, play + 0x5C10, 4))[0] == top - PAGE,
          str(entry))
    want = bytearray(mem)
    want[0x5C03] = 1
    want[0x5C10:0x5C14] = struct.pack("<I", top - PAGE)
    check("spawn_writes: nothing else in the play state changes",
          mod.peek_blob(out, play, 0x6000) == bytes(want))
    check("spawn_writes: the page it used is new (a PAGES record of its own)",
          mod.page_of(blob, top - PAGE)[0] is None and mod.page_of(out, top - PAGE)[0] is not None)

    def end_of_from(b, count=0, extra=True):   # an end state: the count as the game left it
        b = mod.patch_blob(b, [(play + 0x5C03, bytes([count]))])
        if extra:
            b = mod.patch_blob(b, [(play + 0x1600, actor(1, (0, 0, 0), play + 0x1200)),
                                   (play + 0x208C + 0x10 + 8 * 6,
                                    struct.pack("<I", play + 0x1600))])
        return b
    base_counts = mod.actor_counts(blob, play)
    check("spawn_present: an actor more than the host's own is `yes`",
          mod.spawn_present(base_counts, end_of_from(out), play, 1) == "yes")
    check("spawn_present: count taken, no more actors is `gone`",
          mod.spawn_present(base_counts, end_of_from(out, 0, False), play, 1) == "gone")
    check("spawn_present: the count still set is `pending`, never `yes`",
          mod.spawn_present(base_counts, end_of_from(out, 1), play, 1) == "pending")

    cv = mod.cover
    check("cover: the first hosts, then the biggest gain, ties the smaller key",
          cv({1, 2, 3, 4, 5, 9, 8}, {-1: {1, 2}, 5: {2, 3}, 6: {3, 4, 5}, 7: {9}}, [-1]) ==
          [-1, 6, 7] and cv({1}, {5: {1}, 3: {1}}) == [3] and cv({1}, {5: {2}}) == [])

    # --- spawn_one / host_pass with a fake guest: the state it is handed holds the entry, the
    # frames and the saved frame follow the state's own frame ---
    calls, mode = [], ["ok"]

    def fake(build, rom, seconds, log, *opts, script=None):
        with open(os.path.join(opts[opts.index("--state-load") + 1], "guest.bin"), "rb") as f:
            b = f.read()
        i = opts.index("--state-save-at")
        calls.append((int(opts[opts.index("--frames") + 1]), int(opts[i + 1]), b))
        with open(log, "w") as f:
            f.write("guest: END after %s frames\n" % opts[opts.index("--frames") + 1])
        if mode[0] == "ok" and mod.peek_blob(b, play + 0x5C03, 1) == b"\x01":
            b = end_of_from(b)
        os.makedirs(opts[i + 2])
        with open(os.path.join(opts[i + 2], "guest.bin"), "wb") as f:
            f.write(b)
        return 4
    real = mod.guest
    mod.guest = fake
    try:
        rw = os.path.join(sw, "w")
        os.makedirs(rw)
        host_t, meta = (host, None, base_counts), {"input": "docs/input/load-file1.input"}
        r = mod.spawn_one("/nonexistent", "rom", rw, host_t, play, 19, 1, 250, meta, "i019")
        check("spawn_one: the guest is handed the entry; frames from the state's frame",
              r == ("END", "-", "yes") and calls[0][:2] == (1950, 1949) and
              mod.peek_blob(calls[0][2], top - PAGE, 2) == struct.pack("<h", 19),
              str((r, calls[0][:2])))
        with open(os.path.join(host, "guest.bin"), "rb") as f:
            same = f.read() == blob
        check("spawn_one: the host's own state is not written, its run dir removed",
              same and not os.path.exists(os.path.join(rw, "spawn", "i019")))
        mode[0] = "never"
        r = mod.spawn_one("/nonexistent", "rom", rw, host_t, play, 19, 1, 250, meta, "i019")
        check("spawn_one: a spawn the game never took reads `pending`, with a guest END",
              r == ("END", "-", "pending"), str(r))
        mode[0] = "ok"
        # host_pass: the end state's objects, cached; a cache of another frames count is dropped
        shutil.copytree(host, os.path.join(rw, "base.state"))
        table_ = mod.entrance_table(mod.Elf(elf))
        meta = {"input": "docs/input/load-file1.input", "frame": "1700", "table": table_,
                "setup": 0}
        n = len(calls)
        rows = mod.host_pass("/nonexistent", "rom", rw, play, [4, 7], 300, meta, 2)
        check("host_pass: scene, guest, objects, problem per entrance",
              rows == {4: ("3", "END", {1, 5, 7}, "-"), 7: ("3", "END", {1, 5, 7}, "-")}, str(rows))
        check("host_pass: runs 300 frames from the state's frame",
              len(calls) - n == 2 and all(c[:2] == (2000, 1999) for c in calls[n:]),
              str([c[:2] for c in calls[n:]]))
        n = len(calls)
        rows2 = mod.host_pass("/nonexistent", "rom", rw, play, [4, 7, 9], 300, meta, 2)
        check("host_pass: a cached entrance is not run again, a new one is",
              len(calls) - n == 1 and set(rows2) == {4, 7, 9}, str(len(calls) - n))
        n = len(calls)
        mod.host_pass("/nonexistent", "rom", rw, play, [4], 120, meta, 2)
        check("host_pass: a cache of other frames is discarded", len(calls) - n == 1)
    finally:
        mod.guest = real

    # --- item 154: the game's own lists, the params retry, the object route ---
    def cmdfile(headers, lists):
        """A file: headers {offset: [(code, n, u32)]} (offsets from 0x10), lists {offset: bytes}."""
        d = bytearray(0x400)
        for off, cmds in headers.items():
            for i, (code, n, v) in enumerate(cmds):
                struct.pack_into("<BBxxI", d, 0x10 + off + 8 * i, code, n, v)
        for off, b in lists.items():
            d[0x10 + off:0x10 + off + len(b)] = b
        return bytes(d)
    ent = lambda i, p: struct.pack("<hhhhhhhH", i, 1, 2, 3, 0, 0, 0, p)
    room = cmdfile({0: [(0x18, 0, 0x100), (1, 2, 0x200), (11, 2, 0x300), (0x14, 0, 0)],
                    0x40: [(1, 1, 0x240), (0x14, 0, 0)]},
                   {0x100: struct.pack("<III", 0, 0, 0x40), 0x200: ent(59, 6) + ent(18, 0xFFFF),
                    0x240: ent(59, 0x0B), 0x300: struct.pack("<hh", 12, -34)})
    check("zsi_headers: the main header and the alternate the list names (setup 3)",
          mod.zsi_headers(room) == [(0, 0x10), (3, 0x50)], str(mod.zsi_headers(room)))
    a, o = mod.zsi_lists(room)
    check("zsi_lists: command 1 entries (id, params at +14) and command 11's s16 objects per setup",
          a == [(0, 59, 6), (0, 18, 0xFFFF), (3, 59, 0x0B)] and o == [(0, 12), (0, 34)],
          str((a, o)))
    pl, ob = mod.places([("x_0", room), ("y", cmdfile({0: [(1, 1, 0x80), (0x14, 0, 0)]},
                                                      {0x80: ent(59, 6)}))])
    check("places: every file's placements by id, its objects by object",
          pl[59] == [("x_0", 0, 6), ("x_0", 3, 0x0B), ("y", 0, 6)] and ob[34] == [("x_0", 0)],
          str((pl, ob)))
    check("retry_params: the most frequent first, never the params tried, at most three",
          mod.retry_params(pl[59]) == [6, 0x0B] and
          mod.retry_params([("a", 0, 0), ("b", 0, 5), ("c", 0, 4), ("d", 0, 4), ("e", 0, 9),
                            ("f", 0, 1)]) == [4, 1, 5], str(mod.retry_params(pl[59])))
    out = mod.patch_blob(blob, mod.spawn_writes(blob, play, 19, 0xFF06))
    check("spawn_writes: params at the entry's +14",
          struct.unpack("<H", mod.peek_blob(out, top - PAGE + 14, 2))[0] == 0xFF06)
    ob_out = mod.patch_blob(blob, mod.object_writes(blob, play, 12))
    want = bytearray(mem)
    want[0x3A58] = 4
    struct.pack_into("<h", want, 0x3A5C + 0x80 * 3, -12)
    check("object_writes: -object into the slot at the count, buffer and +0xC 0, the count + 1",
          mod.peek_blob(ob_out, play, 0x6000) == bytes(want))
    check("object_writes: none for an object a slot holds, none when 19 slots are full",
          mod.object_writes(blob, play, 7) is None and mod.object_writes(
              mod.patch_blob(blob, [(play + 0x3A58, bytes([19]))]), play, 12) is None)
    check("object_loaded: only a positive id counts",
          not mod.object_loaded(ob_out, play, 12) and not mod.object_loaded(blob, play, 7) and
          mod.object_loaded(mod.patch_blob(ob_out, [(play + 0x3A5C + 0x180,
                                                     struct.pack("<h", 12))]), play, 12))
    seen, load = [], [True]

    def fake_obj(build, rom, seconds, log, *opts, script=None):
        with open(os.path.join(opts[opts.index("--state-load") + 1], "guest.bin"), "rb") as f:
            b = f.read()
        seen.append(b)
        if load[0]:   # the game's object update: the slot's id made positive
            slot = play + 0x3A5C + 0x80 * (mod.peek_blob(b, play + 0x3A58, 1)[0] - 1)
            b = mod.patch_blob(b, [(slot, struct.pack("<h", -struct.unpack(
                "<h", mod.peek_blob(b, slot, 2))[0]))])
        with open(log, "w") as f:
            f.write("guest: END after 9 frames\n")
        i = opts.index("--state-save-at")
        os.makedirs(opts[i + 2])
        with open(os.path.join(opts[i + 2], "guest.bin"), "wb") as f:
            f.write(b)
        return 4
    real = mod.guest
    mod.guest = fake_obj
    try:
        ow_dir = os.path.join(sw, "ow")
        os.makedirs(ow_dir)
        shutil.copytree(host, os.path.join(ow_dir, "base.state"))
        meta = {"input": "docs/input/load-file1.input", "pica": "none"}
        r = mod.host_stage("/nonexistent", "rom", ow_dir, play, -1, 60, meta, 12)
        check("host_stage(obj): handed the base with the object's slot; kept once it is loaded",
              r == (os.path.join(ow_dir, "spawn", "o0012", "end.state"), None) and
              mod.peek_blob(seen[-1], play, 0x6000) == bytes(want), str(r))
        load[0] = False
        r = mod.host_stage("/nonexistent", "rom", ow_dir, play, -1, 60, meta, 34)
        check("host_stage(obj): refused when the end state's slot is still negative",
              r == (None, "stage 1: object 34 not loaded"), str(r))
    finally:
        mod.guest = real

    # --- spawn-report ---
    rr = os.path.join(sw, "rep")
    os.makedirs(rr)
    with open(os.path.join(rr, "spawn.tsv"), "w") as f:
        f.write("1\tbase\tEND\tEND\tyes\t5\n"
                "2\t4\tguest: STOP data abort at pc 0x00461794 (guest code), address 0x8 frame 1"
                "\tEND\tgone\t5\n"
                "3\t4\tguest: STOP data abort at pc 0x00461794 (guest code), address 0x10 frame 9"
                "\t-\t-\t5\n"
                "4\t7\tEND\tpica: STOP LIGHT0_XY frame 40\tyes\t5\n"
                "5\tnohost\t-\t-\t-\t9\n"
                "6\t7\tEND\tEND\tpending\t5\n"
                "7\to12\tEND\tEND\tyes\t12\tobjlist:4 placed:4\n"
                "8\t4\tguest: STOP data abort at pc 0x00000000 (guest code), address 0x0 frame 3"
                "\tEND\tgone\t5\town:x retry:0xff06=END\n"
                "163\t4\tguest: STOP data abort at pc 0x0024a0a0 (guest code), address 0x13c frame 3"
                "\tEND\tgone\t5\topen\n")
    code, o, err = tool("spawn-report", rr)
    lines = o.splitlines()
    check("spawn-report: aborts grouped by pc with their ids and class, then the pica STOP",
          lines[:4] == ["guest\tabort pc 0x00461794\t2\t2 3\t-",
                        "guest\tabort pc 0x00000000\t1\t8\town:x",
                        "guest\tabort pc 0x0024a0a0\t1\t163\town:parent",
                        "pica\tpica: STOP LIGHT0_XY\t1\t4"], o + err)
    check("spawn-report: the object route's ids, nohost, the counts, the summary",
          "object route\t1\t7" in lines and "nohost\t1\t5" in lines and
          "guest\tEND 4 stop 4" in lines and "present\t- 1 gone 3 pending 1 yes 3" in lines and
          lines[-1] == "summary ids 9 hosted 8 nohost 1", o + err)


FAKE_ROMTOOL = '#!/bin/sh\n[ "$1" = romfs-range ] || exit 3\n[ -n "$FAKE_FAIL" ] && { echo "romtool: bad" >&2; exit 1; }\necho "$2:0x1000:0x20"\n'


def sh(args, env=None, cwd=None):
    r = subprocess.run(args, capture_output=True, text=True, cwd=cwd, env={**os.environ, **(env or {})})
    return r.returncode, r.stdout, r.stderr


def region_checks(work, mod, pools):
    rw = os.path.join(work, "region")
    os.makedirs(rw)
    # --- the band table: S38's facts (docs/spikes/S38-regions.md, region-match --facts) ---
    facts = [  # (US address, EUR, JPN)
        (0x00494BE4, 0x00494C04, 0x00494BBC), (0x0041AF74, 0x0041AF98, 0x0041AF4C),
        (0x00448FA4, 0x00448FC4, 0x00448F7C), (0x002EAFE4, 0x002EAFE4, 0x002EAAFC),
        (0x0045238C, 0x004523AC, 0x00452364), (0x002E2E60, 0x002E2E60, 0x002E2978),
        (0x00378FF8, 0x00378FF8, 0x00378FF8), (0x003FD3C4, 0x003FD3C4, 0x003FD3C4),
        (0x0031CBD8, 0x0031CBD8, 0x0031C6F0), (0x00478340, 0x00478360, 0x00478318)]
    ok = all(mod.to_region(u, "usa") == u and mod.to_us(u, "usa") == u and
             mod.to_region(u, "eur") == e and mod.to_us(e, "eur") == u and
             mod.to_region(u, "jpn") == j and mod.to_us(j, "jpn") == u for u, e, j in facts)
    check("regions: S38's facts translate both ways in all three bands", ok)
    check("regions: an address in a band gap has no translation",
          mod.to_region(0x00419F00, "eur") is None and mod.to_region(0x002B7000, "jpn") is None and
          mod.to_us(0x00419F00, "eur") is None)

    # --- scene_files on an image whose scene-pool literals sit at that region's addresses (S38) ---
    alt = 0x0053CC84 + 4 * 0x18
    for name, d, moved in (("eur", 32, {0x004487D0: 0x004487F0, 0x004487DC: 0x004487FC}),
                           ("jpn", -40, {0x004487D0: 0x004487A8, 0x004487DC: 0x004487B4})):
        sp = {**{k + d: v for k, v in pools.items()}, 0x002EAFE4 + (0 if name == "eur" else -1256): 0x004DC400,
              0x002EAFE8 + (0 if name == "eur" else -1256): 0x004DCBA8,
              0x002EAFEC + (0 if name == "eur" else -1256): 0x7A8,
              0x002EAFF0 + (0 if name == "eur" else -1256): SCENES,
              0x002EAFE0 + (0 if name == "eur" else -1256): SAVE,
              0x002E4E8C + (0 if name == "eur" else -1256): 0x0053CC84,
              alt: 0x00378FF8, 0x00379170: SAVE + 0x1000,
              moved[0x004487D0]: 0xFFEF, moved[0x004487DC]: 0xFFF0}
        e = os.path.join(rw, name + "-files.elf")
        make_elf(e, sp, [bytes(4)] * 4, 0x002E4000,
                 [(0x004DC400, b"rom:/scene/n0_info.zsi\0"), (SCENES + 0x8C * 20, b"rom:/scene/s20_info.zsi\0")])
        sf = mod.scene_files(mod.Elf(e), 0)
        check("regions: scene_files reads the %s image's pools" % name.upper(),
              sf == {0: "/scene/n0_info.zsi", 20: "/scene/s20_info.zsi"} and mod.REGION == name, str(sf))
        sp[0x002E4E8C + (0 if name == "eur" else -1256)] = 0x0053CC88
        make_elf(e, sp, [bytes(4)] * 4, 0x002E4000)
        code, out, err = sh(["python3", "-c", "import importlib.util as u,sys;s=u.spec_from_file_location('m',sys.argv[1]);m=u.module_from_spec(s);s.loader.exec_module(m);m.scene_files(m.Elf(sys.argv[2]),0)",
                             TOOL, e])
        check("regions: a changed scene pool of the %s image is refused" % name.upper(),
              code == 2 and "another image" in err, err)

    # --- the region is told by the pools; entrances works on each ---
    entries = [bytes([3, 0, 2, 0x41])] * 5 + [bytes([111, 0, 0, 0])] * 1580
    for name, d in (("eur", 32), ("jpn", -40)):
        e = os.path.join(rw, name + ".elf")
        make_elf(e, {k + d: v for k, v in pools.items()}, entries)
        code, out, err = tool("entrances", e)
        check("regions: entrances reads an image whose pools sit at the %s addresses" % name.upper(),
              code == 0 and out.splitlines()[-1] == "summary scenes 1 entrances 1585", out + err)
        mixed = dict({k + d: v for k, v in pools.items()})
        k0 = 0x00448FA8
        del mixed[k0 + d]
        mixed[k0] = pools[k0]   # one pool at the USA address, the rest at the region's
        make_elf(e, mixed, entries)
        code, out, err = tool("entrances", e)
        check("regions: pools of two regions mixed are refused (%s)" % name.upper(),
              code == 2 and "another image" in err, err)
    us = os.path.join(rw, "us.elf")
    make_elf(us, pools, entries)
    code, out, err = tool("entrances", us)
    check("regions: the USA image is still read", code == 0, err)

    # --- find-play follows the image's region ---
    def state(name, words):
        d = os.path.join(rw, name)
        heap = bytearray(0x1000)
        struct.pack_into("<II", heap, 4, *words)
        make_state(d, [(0x0871E000, bytes(heap))])
        return d
    for name, d, rname in (("eur", 32, "eur"), ("jpn", -40, "jpn")):
        e = os.path.join(rw, rname + "-p.elf")
        make_elf(e, {k + d: v for k, v in pools.items()}, entries)
        own = state("st-" + name, (0x0045238C + d, 0x0044E290 + d))
        usw = state("stu-" + name, (0x0045238C, 0x0044E290))
        code, out, err = tool("find-play", own, e)
        check("regions: find-play with the %s image finds the %s words" % (name.upper(), name.upper()),
              code == 0 and out.split() == ["0x0871e000"], out + err)
        code, out, err = tool("find-play", usw, e)
        check("regions: find-play with the %s image ignores the USA words" % name.upper(),
              code == 0 and out.split() == [], out + err)
        code, out, err = tool("find-play", usw, us)
        check("regions: find-play with the USA image takes the USA words",
              code == 0 and out.split() == ["0x0871e000"], out + err)

    # --- a logged pc is the region's: SPAWN_VERDICTS and GAME_OWN read the USA pc ---
    keep = mod.REGION
    try:
        mod.REGION = "jpn"
        check("regions: jpn pc 0x0031c6f0 is the USA 0x0031CBD8 (id 186: own:parent)",
              mod.SPAWN_VERDICTS.get((mod.us_pc("0x0031c6f0"), 186)) == "own:parent" and
              mod.SPAWN_VERDICTS.get((mod.us_pc("0x0031cbd8"), 186)) is None)
        g = "guest: STOP data abort at pc 0x00478318 (guest code), address 0x10"
        check("regions: game-own names scene 89 setup 5 by the jpn pc",
              mod.game_own(89, 5, g).startswith("game-own (" + g + ")"))
        mod.REGION = "eur"
        g = "guest: STOP data abort at pc 0x00478360 (guest code), address 0x10"
        check("regions: game-own names scene 89 setup 5 by the eur pc",
              mod.game_own(89, 5, g).startswith("game-own (" + g + ")") and
              mod.game_own(89, 5, g.replace("0x00478360", "0x00478340")) ==
              g.replace("0x00478360", "0x00478340"))
        mod.REGION = "usa"
        g = "guest: STOP data abort at pc 0x00478340 (guest code), address 0x10"
        check("regions: game-own with the USA region as before",
              mod.game_own(89, 5, g).startswith("game-own (") and
              mod.us_pc("0x00419f00") == mod.us_pc("0x00419F00"))
    finally:
        mod.REGION = keep

    # --- ROM without a range: romtool romfs-range (tools/rom-range.sh) ---
    rom = os.path.join(rw, "plain.3ds")
    with open(rom, "wb") as f:
        f.write(b"x")
    fake = os.path.join(rw, "build")
    for sub in ("guest", "import"):
        os.makedirs(os.path.join(fake, sub))
    for f in ("guest/guest", "import/code.elf", "pica-replay", "romtool"):
        with open(os.path.join(fake, f), "w") as fh:
            fh.write(FAKE_ROMTOOL if f == "romtool" else "x")
    os.chmod(os.path.join(fake, "romtool"), 0o755)
    env = {"BUILD": fake, "ROM": rom}
    envkeep = {k: os.environ.get(k) for k in ("BUILD", "ROM", "IMAGE")}
    try:
        os.environ.update(env)
        os.environ.pop("IMAGE", None)
        b, r = mod.env_paths()
        check("regions: env_paths gives a plain ROM the range romtool prints", r == rom + ":0x1000:0x20", r)
        os.environ["ROM"] = rom + ":0x2fd800:0x1c00c3f0"
        os.environ["FAKE_FAIL"] = "1"
        b, r = mod.env_paths()
        check("regions: env_paths keeps a given range without calling romtool",
              r == rom + ":0x2fd800:0x1c00c3f0", r)
        check("regions: image_path is BUILD's import/code.elf, or IMAGE",
              mod.image_path(fake) == os.path.join(fake, "import/code.elf"))
        os.environ["IMAGE"] = "/x/y.elf"
        check("regions: IMAGE names another code.elf", mod.image_path(fake) == "/x/y.elf")
        os.environ.pop("IMAGE")
        os.environ["ROM"] = rom
        try:
            mod.env_paths()
            check("regions: a failing romtool is a refusal", False)
        except SystemExit as e:
            check("regions: a failing romtool is a refusal", e.code == 2)
    finally:
        for k, v in envkeep.items():
            if v is None:
                os.environ.pop(k, None)
            else:
                os.environ[k] = v
        os.environ.pop("FAKE_FAIL", None)
    rr = "tools/rom-range.sh"
    t = {"ROMTOOL": os.path.join(fake, "romtool")}
    code, out, err = sh(["sh", rr, rom + ":0x2fd800:0x1c00c3f0"], t)
    check("rom-range.sh: a spec with a range is printed as it is", code == 0 and
          out == rom + ":0x2fd800:0x1c00c3f0\n", out + err)
    code, out, err = sh(["sh", rr, rom], t)
    check("rom-range.sh: a plain file gets romtool's range", code == 0 and out == rom + ":0x1000:0x20\n",
          out + err)
    code, out, err = sh(["sh", rr, rom], {**t, "FAKE_FAIL": "1"})
    check("rom-range.sh: a failing romtool is exit 2", code == 2 and "rom-range:" in err, err)
    code, out, err = sh(["sh", rr, rom + ".nosuch"], t)
    check("rom-range.sh: a missing file is printed as given, for the tool to name",
          code == 0 and out == rom + ".nosuch\n", out + err)
    code, out, err = sh(["sh", rr, "stub.bin:0:1"], t)
    check("rom-range.sh: a decimal range is a range", code == 0 and out == "stub.bin:0:1\n", out + err)
    code, out, err = sh(["sh", rr, rom], {"ROMTOOL": os.path.join(rw, "nosuch")})
    check("rom-range.sh: a missing romtool is exit 2", code == 2 and "no romtool" in err, err)

    # --- the shell tools run it: a failing romtool stops each with the helper's message ---
    bad = {**t, "FAKE_FAIL": "1", "ROM": rom, "BUILD": fake}
    for name, args in (("state-same.sh", ["title", "1", "2"]), ("golden-check.sh", [os.path.join(rw, "g")]),
                       ("route-compare.sh", ["title"])):
        code, out, err = sh(["sh", "tools/" + name, *args], bad)
        check("%s: ROM goes through rom-range.sh" % name,
              code == 2 and "rom-range: romtool romfs-range failed" in out + err, "%d %s %s" % (code, out, err))
    rdir = os.path.join(rw, "recdir")
    os.makedirs(os.path.join(rdir, "save"))
    with open(os.path.join(rdir, "play.input"), "w") as fh:
        fh.write("# --record-input\n# end at frame 10\n")
    with open(os.path.join(rdir, "guest.lines"), "w") as fh:
        fh.write("x\n")
    code, out, err = sh(["sh", "tools/recording.sh", "replay", rdir], bad)
    check("recording.sh: ROM goes through rom-range.sh",
          code == 2 and "rom-range: romtool romfs-range failed" in out + err, "%d %s %s" % (code, out, err))

    # --- tests/rom/run.sh: the region from the ROM's product code, per-region expects, US-only skips ---
    for name, code_, want in (("usa", b"CTR-P-AQEE", "usa"), ("eur", b"CTR-P-AQEP", "eur"),
                              ("jpn", b"CTR-P-AQEJ", "jpn"), ("bad", b"CTR-P-AQEX", None)):
        img = os.path.join(rw, name + ".img")
        d = bytearray(0x400)
        struct.pack_into("<I", d, 0x120, 1)   # NCSD partition 0 at 0x200
        d[0x200 + 0x150:0x200 + 0x150 + len(code_)] = code_
        with open(img, "wb") as f:
            f.write(d)
        chk = os.path.join(rw, "checks-" + name)
        os.makedirs(chk)
        for fn, body in (("a.sh", '# expect: usa-line\n# expect-eur: eur-line\n# expect-jpn: jpn-line\n'
                                  'case $REGION in usa) echo usa-line;; eur) echo eur-line;; jpn) echo jpn-line;; esac\n'),
                         ("b.sh", '# expect: ran-b\n# us-only: the reason\necho ran-b\n'),
                         ("c.sh", '# expect: ran-c\necho ran-c\n'),
                         ("d.sh", '# expect: ran-d\n# expect-eur: ran-d-eur\n# us-only: pinned to the USA\n'
                                  'case $REGION in eur) echo ran-d-eur;; *) echo ran-d;; esac\n')):
            with open(os.path.join(chk, fn), "w") as f:
                f.write(body)
        code, out, err = sh(["sh", "tests/rom/run.sh", "--checks-only"],
                            {"ROM": img + ":0x1:0x1", "ROM_CHECKS": chk, "ROM_STAGE_DIR": os.path.join(rw, "stage-" + name)})
        text = out + err
        if want is None:
            check("run.sh: an unknown product code is a FAIL naming it",
                  code == 1 and "CTR-P-AQEX" in text and "ROM STAGE: FAIL" in text, text)
            continue
        lines = text.splitlines()
        exp_a = "ok:   ROM check a: %s-line" % want
        skip_b = "skip  ROM check b: US-only: the reason (%s)" % want
        run_b = "ok:   ROM check b: ran-b"
        run_d = "ok:   ROM check d: ran-d-eur" if want == "eur" else \
            ("ok:   ROM check d: ran-d" if want == "usa" else "skip  ROM check d: US-only: pinned to the USA (jpn)")
        check("run.sh: region %s takes its own expect line" % want, code == 0 and exp_a in lines, text)
        check("run.sh: region %s: a us-only check %s" % (want, "runs" if want == "usa" else "is a named skip"),
              (run_b if want == "usa" else skip_b) in lines, text)
        check("run.sh: region %s: a check with neither runs on the USA line, an own expect beats us-only" % want,
              "ok:   ROM check c: ran-c" in lines and run_d in lines, text)
        check("run.sh: region %s is named in the notes, the four checks counted" % want,
              ("note  ROM region: %s" % want) in lines and "note  ROM checks: 4 in %s" % chk in lines, text)


def main():
    work = sys.argv[1]
    shutil.rmtree(work, ignore_errors=True)
    os.makedirs(work)
    pools = {0x00448FA4: ENTRANCES, 0x00448FA8: SCENES, 0x00448F9C: SAVE,
             0x004487CC: SAVE + 0x1500, 0x004487D8: SAVE + 0x1000, 0x004487D4: 0x7AAC,
             0x00449A0C: SAVE}

    # --- entrances ---
    entries = [bytes([3, 0, 2, 0x41])] * 4 + [bytes([0, 1, 2, 0x41])] * 2 + \
              [bytes([111, 0, 2, 0x41])] + [bytes([0xFF, 0, 2, 0x41])] + [bytes([3, 5, 0, 0])]
    entries += [bytes([111, 0, 0, 0])] * (1585 - len(entries))   # the rest: past the scenes
    elf = os.path.join(work, "code.elf")
    make_elf(elf, pools, entries)
    code, out, err = tool("entrances", elf)
    lines = out.splitlines()
    check("entrances exit", code == 0, err)
    check("scene 0 first entrance 4, 2 entries", "scene\t0\t4\t2" in lines, out)
    check("scene 3 first entrance 0, 5 entries", "scene\t3\t0\t5" in lines, out)
    check("scene 111 (past the table) and -1 left out",
          not any(l.startswith(("scene\t111\t", "scene\t-1\t")) for l in lines), out)
    check("summary counts the whole table", lines[-1] == "summary scenes 2 entrances 1585", out)
    bad = os.path.join(work, "other.elf")
    make_elf(bad, {**pools, 0x00448FA8: SCENES + 4}, entries)
    code, out, err = tool("entrances", bad)
    check("another image refused", code == 2 and "another image" in err, err)

    # --- find-play, patch, peek ---
    play = 0x0871E840
    heap = bytearray(0x8000)
    struct.pack_into("<II", heap, 4, 0x0045238C, 0x0044E290)   # P+4, P+8 at P = run start
    struct.pack_into("<II", heap, 0x7004, 0x0045238C, 0x0044E291)   # a near miss
    heap[0x5C30:0x5C38] = b"\x11\x22\x33\x44\x55\x66\x77\x88"
    # P+0x5C2D lies in a page the state stores; P+0x6000.. is not stored (a hole)
    st = os.path.join(work, "base.state")
    make_state(st, [(0x00587000, bytes(0x958) + bytes([0x11, 0x02, 0, 0]) + bytes(PAGE - 0x95C)),
                    (play, bytes(heap[:0x6000])), (play + 0x7000, bytes(heap[0x7000:0x8000]))])
    code, out, err = tool("find-play", st)
    check("find-play names the one P", code == 0 and out.split() == ["0x%08x" % play], out + err)
    new = os.path.join(work, "new.state")
    code, out, err = tool("patch", st, new, "0x%x" % play, "361")
    check("patch exit", code == 0, err)
    _, out, _ = tool("peek", new, "0x%x" % (play + 0x5C2C), "8")
    want = bytearray(heap[0x5C2C:0x5C34])
    want[1] = 20
    want[6:8] = struct.pack("<h", 361)
    check("patch writes trigger 20 and the s16 entrance, nothing else", out.strip() == want.hex(),
          out)
    _, out, _ = tool("peek", st, "0x%x" % (play + 0x5C2C), "8")
    check("the source state is unchanged", out.strip() == bytes(heap[0x5C2C:0x5C34]).hex(), out)
    check("meta.txt copied", os.path.isfile(os.path.join(new, "meta.txt")))
    _, out, _ = tool("peek", new, "0x%x" % SAVE, "4")
    check("peek reads SAVE word 0", out.strip() == "11020000", out)
    # a play state whose fields lie in a page the state did not store
    hole = os.path.join(work, "hole.state")
    make_state(hole, [(0x00587000, bytes(PAGE))])
    new2 = os.path.join(work, "hole2.state")
    code, out, err = tool("patch", hole, new2, "0x%x" % 0x09000000, "0x7fff")
    _, out, _ = tool("peek", new2, "0x%x" % (0x09000000 + 0x5C2C), "8")
    check("an unstored page gets its own PAGES record", code == 0 and
          out.strip() == "001400000000ff7f", out + err)
    with open(os.path.join(new2, "guest.bin"), "rb") as f:
        tail = f.read()[-8:]
    check("END stays last", tail == struct.pack("<II", 0, 0), tail.hex())

    # --- report ---
    rep = os.path.join(work, "rep")
    os.makedirs(rep)
    with open(os.path.join(rep, "sweep.tsv"), "w") as f:
        f.write("0\t0\tguest: STOP unimplemented svc 0x99 Foo\t-\tyes\n")
        f.write("1\t4\tEND\tpica: STOP BAR (0x123) frame 16290\tyes\n")
        f.write("2\t40\tEND\tpica: STOP BAR (0x123) frame 16301\tLOST\n")
        f.write("3\t361\tEND\tEND\tyes\n")
    code, out, err = tool("report", rep)
    lines = out.splitlines()
    check("report groups one pica stop over two frames",
          "pica\tpica: STOP BAR (0x123)\t2\t1/4 2/40(LOST)" in lines, out)
    check("report keeps the guest stop", "guest\tguest: STOP unimplemented svc 0x99 Foo\t1\t0/0"
          in lines, out)
    check("report summary", lines[-1] == "summary scenes 4 loaded 3 lost 1 with-stop 3", out)

    code, out, err = tool("patch", st)
    check("bad usage refused", code == 2, err)

    # --- patch never removes its source or a dir that is not a state ---
    code, out, err = tool("patch", st, st + "/", "0x%x" % play, "1")
    check("patch onto its own source refused, source kept", code == 2 and
          os.path.isfile(os.path.join(st, "guest.bin")), err)
    keep = os.path.join(work, "saves")
    os.makedirs(keep)
    with open(os.path.join(keep, "save00.bin"), "w") as f:
        f.write("x")
    code, out, err = tool("patch", st, keep, "0x%x" % play, "1")
    check("patch onto a dir without guest.bin refused, dir kept", code == 2 and
          os.path.isfile(os.path.join(keep, "save00.bin")), err)
    inner = os.path.join(new, "inner.state")
    make_state(inner, [(0x00587000, bytes(PAGE))])
    code, out, err = tool("patch", inner, new, "0x%x" % play, "1")
    check("patch onto a dir that holds its source refused, source kept", code == 2 and
          os.path.isfile(os.path.join(inner, "guest.bin")), err)
    shutil.rmtree(inner)
    code, out, err = tool("patch", st, new, "0x%x" % play, "2")
    check("patch replaces an older patched state", code == 0, err)
    # the last 4 bytes of a run belong to it; the 4 after it do not (a new record, END last)
    edge = os.path.join(work, "edge.state")
    make_state(edge, [(0x0A000000, bytes(PAGE)), (0x0A002000, b"\xaa" * PAGE)])
    p0 = 0x0A001000 - 0x5C34   # P+0x5C32..33 the run's last two bytes, P+0x5C2D inside it
    code, out, err = tool("patch", edge, os.path.join(work, "edge2.state"), "0x%x" % p0, "0x1234")
    _, o1, _ = tool("peek", os.path.join(work, "edge2.state"), "0x%x" % (p0 + 0x5C2C), "8")
    _, o2, _ = tool("peek", os.path.join(work, "edge2.state"), "0x0a002000", "4")
    check("a write ending at a run's last byte stays in it", code == 0 and
          o1.strip() == "0014000000003412" and o2.strip() == "aaaaaaaa", o1 + o2 + err)
    p2 = 0x0A001000 - 0x5C32   # the entrance on the first byte after a run: a record of its own
    code, out, err = tool("patch", edge, os.path.join(work, "edge4.state"), "0x%x" % p2, "0x1234")
    _, o1, _ = tool("peek", os.path.join(work, "edge4.state"), "0x0a001000", "2")
    _, o2, _ = tool("peek", os.path.join(work, "edge4.state"), "0x0a002000", "4")
    _, o3, _ = tool("find-play", os.path.join(work, "edge4.state"))
    check("a write just past a run gets its own page", code == 0 and o1.strip() == "3412" and
          o2.strip() == "aaaaaaaa" and o3 == "", o1 + o2 + o3 + err)
    p1 = 0x0A001000 - 0x5C33   # the s16 entrance across a page boundary
    code, out, err = tool("patch", edge, os.path.join(work, "edge3.state"), "0x%x" % p1, "1")
    check("a write across a page boundary refused", code == 2 and "page boundary" in err, err)
    for at, name in ((0x00448FA4, "ENTRANCES"), (0x00448F9C, "SAVE"),
                     (0x004487CC, "SAVE + 0x1500"), (0x004487D8, "SETUP_BASE"),
                     (0x004487D4, "DAY_SPAN"), (0x00449A0C, "SAVE (new game)")):
        make_elf(bad, {**pools, at: pools[at] + 4}, entries)
        code, out, err = tool("entrances", bad)
        check("a pool naming another %s refused" % name, code == 2 and "another image" in err, err)

    # --- classify: a row reads END / END / yes only on its own evidence ---
    spec = importlib.util.spec_from_file_location("scene_sweep", TOOL)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    cl = os.path.join(work, "cl")
    os.makedirs(cl)

    def f(name, text):
        path = os.path.join(cl, name)
        with open(path, "w") as fh:
            fh.write(text)
        return path
    gend = f("g-end", "guest: STATE loaded\nguest: END after 16500 frames\n")
    gstop = f("g-stop", "guest: STOP unimplemented svc 0x99 Foo\nguest: END after 1 frames\n")
    gnone = f("g-none", "qemu: uncaught target signal 11\n")
    pend = f("p-end", "frame 16200 top 0 bottom 0\npica: END after 16501 frames\n")
    pstop = f("p-stop", "pica: STOP BAR (0x123) frame 16290\n")
    pnone = f("p-none", "frame 16200 top 0 bottom 0\n")
    endst = os.path.join(cl, "end")
    make_state(endst, [(0x00587000, bytes(0x958) + struct.pack("<I", 361) + bytes(PAGE - 0x95C))])
    nosave = os.path.join(cl, "nosave")
    make_state(nosave, [(0x08000000, bytes(PAGE))])
    eb, nb = os.path.join(endst, "guest.bin"), os.path.join(nosave, "guest.bin")
    C = mod.classify
    check("clean run", C(4, gend, eb, 0, pend, 361, 529) == ("END", "END", "yes"))
    check("END line but exit 139", C(139, gend, eb, 0, pend, 361, 529)[0] == "exit 139")
    check("exit 4 without END line", C(4, gnone, eb, 0, pend, 361, 529)[0] == "exit 4")
    check("guest STOP wins over END", C(3, gstop, eb, 0, pend, 361, 529)[0] ==
          "guest: STOP unimplemented svc 0x99 Foo")
    check("pica STOP", C(4, gend, eb, 0, pstop, 361, 529)[1] == "pica: STOP BAR (0x123) frame 16290")
    check("pica without END", C(4, gend, eb, 0, pnone, 361, 529)[1] == "no END (0)")
    check("pica END line but exit 1", C(4, gend, eb, 1, pend, 361, 529)[1] == "no END (1)")
    check("pica timeout", C(4, gend, eb, "timeout", pnone, 361, 529)[1] == "timeout")
    check("nothing replayed", C(139, gnone, None, None, pnone, 361, 529) == ("exit 139", "-", "-"))
    check("SAVE word another entrance: LOST", C(4, gend, eb, 0, pend, 362, 529)[2] == "LOST")
    check("SAVE page not stored: LOST, never yes", C(4, gend, nb, 0, pend, 0, 529)[2] == "LOST")
    check("the base's own entrance: same, never yes", C(4, gend, eb, 0, pend, 361, 361)[2] == "same")
    check("no end state", C(4, gend, os.path.join(cl, "missing"), 0, pend, 361, 529)[2] == "-")

    # --- the base's save dir and meta (item 149): copied, never written; a base without meta is
    # the village one; a base without a renderer.bin makes rows whose pica column is `-` ---
    sv = os.path.join(work, "sv")
    os.makedirs(sv)
    for n, body in (("save00.bin", b"AA"), ("system.dat", b"BB")):
        with open(os.path.join(sv, n), "wb") as fh:
            fh.write(body)
    dst = os.path.join(work, "sv-dst")
    mod.copy_save(sv, dst)
    got = sorted(os.listdir(os.path.join(dst, "savedata")))
    check("copy_save: a flat dir lands under savedata/", got == ["save00.bin", "system.dat"],
          str(got))
    with open(os.path.join(dst, "savedata", "save00.bin"), "ab") as fh:
        fh.write(b"zz")   # the game writes its copy
    with open(os.path.join(sv, "save00.bin"), "rb") as fh:
        check("copy_save: the original is not written", fh.read() == b"AA")
    dst2 = os.path.join(work, "sv-dst2")
    mod.copy_save(dst, dst2)   # a dir that has savedata/ already
    check("copy_save: a dir with savedata/ is copied from it",
          sorted(os.listdir(os.path.join(dst2, "savedata"))) == ["save00.bin", "system.dat"])
    emp = os.path.join(work, "sv-empty")
    os.makedirs(emp)
    for src, what in ((os.path.join(work, "nope"), "a missing dir"), (emp, "an empty dir")):
        try:
            mod.copy_save(src, os.path.join(work, "sv-dst3"))
            check("copy_save refuses " + what, False)
        except SystemExit:
            check("copy_save refuses " + what, not os.path.exists(os.path.join(work, "sv-dst3")))
    wm = os.path.join(work, "meta-work")
    os.makedirs(wm)
    check("a base without base.meta is the village base", mod.read_meta(wm) ==
          {"save": "", "input": "docs/input/village.input", "frame": "16200", "pica": "ok"})
    meta = {"save": "/x/y", "input": "docs/input/a.input", "frame": "1700",
            "pica": "pica: STOP FOO frame 5"}
    mod.write_meta(wm, meta)
    check("base.meta round trip", mod.read_meta(wm) == meta)
    with open(os.path.join(wm, "base.meta"), "a") as fh:
        fh.write("frame\tabc\n")
    try:
        mod.read_meta(wm)
        check("a non-numeric frame in base.meta refused", False)
    except SystemExit:
        check("a non-numeric frame in base.meta refused", True)
    wr = os.path.join(work, "report-work")
    os.makedirs(wr)
    with open(os.path.join(wr, "sweep.tsv"), "w") as fh:
        fh.write("1\t10\tEND\t-\tyes\n2\t20\tEND\t-\tyes\n3\t30\tguest: STOP x frame 9\t-\tyes\n")
    code, out, err = tool("report", wr)
    check("report: a guest-only row without a pica replay is no stop", code == 0 and
          out.splitlines()[-1] == "summary scenes 3 loaded 3 lost 0 with-stop 1", out + err)
    code, out, err = tool("base", wr, "--frame", "0")
    check("base: a frame of 0 refused", code == 2, err)
    code, out, err = tool("base", wr, "--bogus", "1")
    check("base: an unknown option refused", code == 2, err)

    # --- a grotto's entrance also gets return place 1 (SAVE + 0x150C), as from a hole ---
    link = play + 0x7100
    hp, lk = bytearray(heap), bytearray(0x200)
    struct.pack_into("<h", hp, 0x104, 85)
    struct.pack_into("<I", hp, 0x20AC, link)
    hp[0x4C30] = 7
    struct.pack_into("<I", hp, 0x222C, 0xA1A2A3A4)
    struct.pack_into("<I", hp, 0x2248, 0xB1B2B3B4)
    struct.pack_into("<3f", lk, 40, 1.5, -2.0, 3.25)
    struct.pack_into("<H", lk, 0xBE, 0x99FF)
    hp[0x7100:0x7300] = lk

    def grotto_state(name, scene=85, at=link):
        h = bytearray(hp)
        struct.pack_into("<h", h, 0x104, scene)
        struct.pack_into("<I", h, 0x20AC, at)
        d = os.path.join(work, name)
        make_state(d, [(0x00587000, bytes(0x958) + bytes([0x11, 0x02, 0, 0]) + bytes(PAGE - 0x95C)),
                       (play, bytes(h[:0x6000])), (play + 0x7000, bytes(h[0x7000:0x8000]))])
        return d

    def place_1(src, entrance, *opts):
        """The exit code and the page of the return places after a patch to `entrance`."""
        d = os.path.join(work, "grotto-out.state")
        code, _, err = tool("patch", src, d, "0x%x" % play, str(entrance), *opts)
        if code != 0:
            return code, err
        with open(os.path.join(d, "guest.bin"), "rb") as fh:
            return code, mod.peek_blob(fh.read(), 0x00588000, PAGE)
    gr = grotto_state("grotto.state")
    full = bytearray(PAGE)
    full[0xE64:0xE80] = (struct.pack("<3fHHhBB", 1.5, -2.0, 3.25, 0x99FF, 0x4FF, 0x211, 7, 0xFF)
                         + struct.pack("<II", 0xA1A2A3A4, 0xB1B2B3B4))
    child, adult = ("--age", "child", "--time", "day"), ("--age", "adult", "--time", "day")
    for ent, opts, filled in ((0x3F, child, True), (0x3E, child, False), (0x42, child, True),
                              (0x43, child, False), (0x3D, adult, True), (0x41, adult, False),
                              (0x36D, child, True), (0x371, child, False), (0x598, child, True),
                              (0x5C7, child, True), (0x5C8, child, False), (0x5FC, child, True),
                              (0x600, child, False), (361, child, False)):
        code, got = place_1(gr, ent, *opts)
        check("return place 1 for entrance 0x%x %s: %s" % (ent, opts[1], filled),
              code == 0 and got == bytes(full if filled else PAGE), str(got)[:200])
    for scene in (60, 62):
        code, got = place_1(grotto_state("in%d.state" % scene, scene), 0x3F, *child)
        check("return place 1 is kept when the base stands in scene %d" % scene,
              code == 0 and got == bytes(PAGE), str(got)[:200])
    code, got = place_1(grotto_state("nolink.state", at=0), 0x3F, *child)
    check("a grotto's entrance without Link in the base refused", code == 2 and "no Link" in got,
          str(got)[:200])

    # --- the variant (item 149): --age / --time write AGE_NEXT (P+0x5C00, a byte; not AGE, SAVE+4),
    # TIME (SAVE+0xC, a halfword) and NIGHT (SAVE+0x10, a word), nothing else ---
    def blob_of(d):
        with open(os.path.join(d, "guest.bin"), "rb") as fh:
            return fh.read()

    def page(d, addr, n):
        return mod.peek_blob(blob_of(d), addr, n)

    src_save, src_play = page(st, 0x00587000, PAGE), page(st, play, 0x6000)
    for opts, age, time, night in ((("--age", "child", "--time", "night"), 1, 0x0000, 1),
                                   (("--age", "adult", "--time", "day"), 0, 0x8000, 0),
                                   (("--time", "0x4555"), None, 0x4555, 0),
                                   (("--time", "0x4554"), None, 0x4554, 1),
                                   (("--time", "49152"), None, 0xC000, 0),
                                   (("--time", "0xc001"), None, 0xC001, 1),
                                   (("--age", "child"), 1, None, None)):
        name = " ".join(opts)
        out_d = os.path.join(work, "var.state")
        code, out, err = tool("patch", st, out_d, "0x%x" % play, "361", *opts)
        want_save, want_play = bytearray(src_save), bytearray(heap[:0x6000])
        want_play[0x5C2D] = 20
        want_play[0x5C32:0x5C34] = struct.pack("<h", 361)
        if age is not None:
            want_play[0x5C00] = age
        if time is not None:
            want_save[0x964:0x966] = struct.pack("<H", time)
            want_save[0x968:0x96C] = struct.pack("<I", night)
        check("variant %s: exit" % name, code == 0, err)
        got_save, got_play = page(out_d, 0x00587000, PAGE), page(out_d, play, 0x6000)
        check("variant %s: SAVE page as written" % name, got_save == bytes(want_save),
              got_save[0x958:0x970].hex())
        check("variant %s: play state as written" % name, got_play == bytes(want_play),
              got_play[0x5C00:0x5C08].hex())
    check("variant: the source state is unchanged",
          page(st, 0x00587000, PAGE) == src_save and page(st, play, 0x6000) == src_play)
    for i, opts in enumerate((("--age", "teen"), ("--age", "Child"), ("--time", "noon"),
                              ("--time", "0x10000"), ("--time", "-1"), ("--time", ""),
                              ("--season", "1"), ("--age",))):
        out_d = os.path.join(work, "bad%d.state" % i)   # one each: a failure cannot hide the next
        code, out, err = tool("patch", st, out_d, "0x%x" % play, "361", *opts)
        check("variant %s refused, nothing written" % " ".join(opts),
              code == 2 and not os.path.exists(out_d), err)
    check("variant label, child night", mod.variant_label(blob_of(st), (1, 0)) ==
          "child/night setup 1")
    check("variant label, the base's own age, a raw time",
          mod.variant_label(blob_of(st), (None, 0x1234)) == "adult/0x1234 setup 3")
    check("variant label, adult day", mod.variant_label(blob_of(st), (0, 0x8000)) ==
          "adult/day setup 2")
    sv_ok = bytearray(PAGE)
    struct.pack_into("<H", sv_ok, 0x958 + 0x15A4 - 0x1000, 0xFFFF)
    struct.pack_into("<H", sv_ok, 0x958 + 0x15A0 - 0x1000, 0xFFEF)
    clean = bytes(PAGE)
    ok_st = os.path.join(work, "vb-ok")
    make_state(ok_st, [(0x00587000, clean), (0x00588000, bytes(sv_ok))])
    check("variant blockers: none on a clean base", mod.variant_blockers(blob_of(ok_st)) == [],
          str(mod.variant_blockers(blob_of(ok_st))))
    for at, n, value, what in ((0x00588958 + 0x4E4, 4, 3, "a cutscene setup"),
                               (0x00587958 + 8, 4, 0xFFF1, "a cutscene setup"),
                               (0x00587958 + 0x15A4, 2, 0x1234, "replaces the time"),
                               (0x00587958 + 0x15A0, 2, 0xFFF0, "replaces SAVE+8")):
        sv = bytearray(sv_ok)
        base_page = bytearray(clean)
        tgt = base_page if at < 0x00588000 else sv
        struct.pack_into("<I" if n == 4 else "<H", tgt, at % PAGE, value)
        d = os.path.join(work, "vb-%x" % at)
        make_state(d, [(0x00587000, bytes(base_page)), (0x00588000, bytes(sv))])
        got = mod.variant_blockers(blob_of(d))
        check("variant blocker at 0x%x named" % at, len(got) == 1 and what in got[0], str(got))
    rv = os.path.join(work, "report-variant")
    os.makedirs(rv)
    with open(os.path.join(rv, "sweep.tsv"), "w") as fh:
        fh.write("1\t10\tEND\tEND\tyes\tchild/night setup 1\tsetup=1 age=1 time=0x0000\n"
                 "2\t20\tEND\tEND\tyes\tchild/night setup 1\tsetup=7 age=1 time=0x0000\n"
                 "3\t30\tEND\tEND\tLOST\tchild/night setup 1\t-\n"
                 "4\t40\tEND\tEND\tyes\n")
    code, out, err = tool("report", rv)
    check("report: the variant's rows counted, the others listed", code == 0 and
          "variant\tchild/night setup 1\tas-expected 1\tother 2\t2/20(setup=7) 3/30(-)"
          in out.splitlines(), out + err)
    check("report: a 5-column row still read", out.splitlines()[-1] ==
          "summary scenes 4 loaded 3 lost 1 with-stop 0", out)

    # --- the scene column (item 149): the scene the game loads, ENTRANCES[entrance + setup]
    # (site 0x00448F28), not ENTRANCES[entrance]; scene = 10 + index for the first 12 entries ---
    e2 = [bytes([10 + i, 0, 0, 0]) for i in range(12)]
    e2 += [bytes([111, 0, 0, 0])] * (1585 - len(e2))
    elf2 = os.path.join(work, "setup.elf")
    make_elf(elf2, pools, e2)
    table = mod.entrance_table(mod.Elf(elf2))
    meta = {"setup": 3, "table": table, "label": "adult/night setup 3"}
    ro = getattr(mod, "row_of", None)
    ls = getattr(mod, "loaded_scene", None)
    check("loaded_scene adds the setup to the entrance", ls is not None and
          ls(table, 5, 3) == 18 and ls(table, 5, 0) == 15 and ls(table, 1583, 3) is None)
    row = ro(meta, 5, "END", "END", "yes", "-") if ro else None
    check("row: no end state, the expected setup picks the scene", row == (
        "18", "5", "END", "END", "yes", "adult/night setup 3", "-", "3"), str(row))
    row = ro(meta, 5, "END", "END", "yes", "setup=1 age=1 time=0x8000") if ro else None
    check("row: the end state's setup wins (the game's own rule)", row == (
        "16", "5", "END", "END", "yes", "adult/night setup 3", "setup=1 age=1 time=0x8000", "1"),
        str(row))
    row = ro({**meta, "setup": 0}, 5, "END", "END", "yes", "-") if ro else None
    check("row: setup 0 reads the entrance's own scene", row is not None and row[0] == "15" and
          row[-1] == "0", str(row))
    row = ro(meta, 1583, "sweep error: x", "-", "-", "-") if ro else None
    check("row: past the table the scene is ?", row is not None and row[0] == "?" and
          row[-1] == "3", str(row))
    fe = mod.first_entrances(mod.Elf(elf2), 3) if ls else None
    check("first_entrances with a setup: the scene is the loaded one", fe is not None and
          fe.get(13) == (0, 1) and fe.get(10) is None and fe.get(21) == (8, 1) and
          fe.get(111) is None, str(fe))
    vs = getattr(mod, "variant_setup", None)
    check("variant_setup: the setup the variant should give", vs is not None and
          vs(blob_of(st), (1, 0x8000))[2] == 0 and vs(blob_of(st), (1, 0))[2] == 1 and
          vs(blob_of(st), (0, 0x8000))[2] == 2 and vs(blob_of(st), (0, 0))[2] == 3)

    cutscene_checks(work, mod, st, play, heap, pools, blob_of)
    random_checks(work, mod, elf, play, heap)
    spawn_checks(work, mod, pools)
    region_checks(work, mod, pools)

    for f in fails:
        print("FAIL: " + f)
    print("SCENE SWEEP CHECK: %s %d cases" % ("FAIL" if fails else "PASS", cases))
    sys.exit(1 if fails else 0)


main()
