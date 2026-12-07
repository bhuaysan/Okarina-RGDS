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
`patch` must refuse to overwrite its source or a dir that is not a state; `patch --age/--time` must
write AGE, AGE_NEXT, TIME and NIGHT with the values of each option (NIGHT by the day range's
edges) and nothing else, and refuse a bad option value; `variant_label`/`variant_blockers` and the
report's variant line read the 7-column rows, a 5-column row still reads; a row's scene is the scene byte of
ENTRANCES[entrance + setup] (the end state's setup, else the expected one) and `first_entrances` takes it too. SCENE_SWEEP names the tool (default tools/scene-sweep.py), for the revert experiments.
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


def make_elf(path, pools, entries):
    body = bytearray(SEG_END - SEG)
    for at, value in pools.items():
        struct.pack_into("<I", body, at - SEG, value)
    for i, e in enumerate(entries):
        body[ENTRANCES - SEG + 4 * i:ENTRANCES - SEG + 4 * i + 4] = e
    eh = bytearray(52)
    eh[:7] = b"\x7fELF\x01\x01\x01"
    struct.pack_into("<HHIIIIIHHHHHH", eh, 16, 2, 40, 1, SEG, 52, 0, 0, 52, 32, 1, 0, 0, 0)
    ph = struct.pack("<8I", 1, 0x1000, SEG, SEG, len(body), len(body), 6, 0x1000)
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

    # --- the variant (item 149): --age / --time write AGE (SAVE+4, a word) and AGE_NEXT (P+0x5C00, a
    # byte), TIME (SAVE+0xC, a halfword) and NIGHT (SAVE+0x10, a word), nothing else ---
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
            want_save[0x95C:0x960] = struct.pack("<I", age)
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

    for f in fails:
        print("FAIL: " + f)
    print("SCENE SWEEP CHECK: %s %d cases" % ("FAIL" if fails else "PASS", cases))
    sys.exit(1 if fails else 0)


main()
