#!/usr/bin/env python3
"""The scene sweep (ROADMAP item 132, sweep a): every scene loaded by the game's own entrance
number, a few seconds each, then replayed; the guest's and the renderer's STOP lines by scene.

  python3 tools/scene-sweep.py entrances <code.elf>
  python3 tools/scene-sweep.py base <work> [--save <dir> --input <file> --frame <n>]
                                                  (default: the village run, ~3 minutes)
  python3 tools/scene-sweep.py find-play <state-dir>
  python3 tools/scene-sweep.py patch <state-in> <state-out> <play> <entrance>
  python3 tools/scene-sweep.py peek <state-dir> <address> [<length>]
  python3 tools/scene-sweep.py run <work> [--frames K] [--only S,S..] [--jobs J] [--every]
  python3 tools/scene-sweep.py report <work>

How a scene is loaded (the game's own path, read from code.elf with REA and llvm-objdump; REA
Evidence ev_21dd724127483fa9 (the scene file names' table, stride 0x8C), ev_2e0ab85d7c1b4bab (the
nine code references to the entrance table), ev_8e58109d69714c0e; addresses, never bytes):
- The entrance table (ENTRANCES, 4-byte entries; byte 0 the scene number, signed) is indexed by the
  entrance number: sites 0x0047C3D4-0x0047C3E0 (an s16 entrance, `ldrsb` of `table + 4 * n`),
  0x00448F28-0x00448F38 (the save block's word 0 plus a setup index, then the same load).
- The scene table (SCENES, 0x8C bytes a scene) is indexed by that byte: site 0x00448F38-0x00448F48
  (scene * 0x8C + SCENES). Its end is the next literal the code names, 0x00549138 (111 scenes).
- The save block (SAVE) holds the current entrance in its word 0 (site 0x00448F20).
- The play state (P, a heap object handed to its update 0x002E2E60 in r0): P + 0x5C2D is a
  signed byte that starts a scene change when it is neither 0 nor -20 (0x002E2F20-0x002E2F5C),
  P + 0x5C32 the s16 entrance it goes to (0x002E3084, the table read of the change's first step).
The sweep patches a savestate (docs/savestate.md: PAGES records are guest memory, read by the load
as they stand): P + 0x5C32 := the entrance, P + 0x5C2D := 20; the loaded game then changes scene
as if Link had walked into an exit. One run per scene, with that scene's first entrance (or, with
--every, one per entrance); the run's end state is saved, and its SAVE word 0 must be the entrance,
else the row says LOST (`-`: the run left no end state).

`base` makes <work>/base.state (docs/input/village.input to frame 16200, Link standing in the
Kokiri village, with --capture) and <work>/renderer.bin (pica-replay digest --save 16200).
--save <dir> starts the base from that save dir (the owner's 100 % save, Savefiles/..._100/:
its files, or its savedata/, are copied into <work>/base.save/savedata/; the original is never
written), --input <file> and --frame <n> name the script and the frame of the state
(docs/input/load-file1.input, 1700: file 1 loaded, Link standing in the Temple of Time). What
the base was made with is kept in <work>/base.meta. `run` gives each run an empty --save-dir
(a state load brings the state's own save files and refuses a --save-dir that holds any) and
uses the base's frame and input script (a state load refuses another script than the one its
HID record was saved with). When the renderer stops before the base frame
(pica-replay digest --save ends with a STOP) there is no renderer.bin: base.meta says so with the
STOP line, `run` then makes no recording and the pica column reads `-` (guest side only).
`run` loads it once per scene (its first entrance; --every: once per entrance) with a fresh
--save-dir (mktemp -d), --capture, --frames <base frame>+K (default K 300, ten seconds),
--state-save-at at the last frame, then replays the recording from renderer.bin
(pica-replay digest --load). Rows
go to <work>/sweep.tsv, one per run:
  scene  entrance  guest(first STOP | END | exit n)  pica(first STOP | END | -)  loaded(yes|LOST|-)
`report` groups the rows by STOP line. Nothing here writes outside <work>; the ROM range is
ROM (as tools/state-same.sh) and the binaries BUILD (default build).
"""
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
USAGE = __doc__.split("\n\n")[1]

# ASSUMPTION: the addresses below are those of the USA Rev 1 code.elf (the literal pools at
# 0x00448FA4, 0x00448FA8 and 0x00448F9C name the tables and SAVE; 0x00549138, the scene table's
# end, is a literal of three other sites); flips for another image - `entrances` and `run` check the
# three pools and refuse an image where they differ.
ENTRANCES = 0x00543BB8
SCENES = 0x00545484
SCENES_END = 0x00549138
SCENE_SIZE = 0x8C
SAVE = 0x00587958
POOLS = {0x00448FA4: ENTRANCES, 0x00448FA8: SCENES, 0x00448F9C: SAVE}
TRIGGER, NEXT = 0x5C2D, 0x5C32      # offsets in the play state (sites above)
TRIGGER_GO = 20                     # any value but 0 and -20 starts the change (0x002E2F58)
BASE_FRAME = 16200
VILLAGE_INPUT = "docs/input/village.input"
PAGE = 0x1000
REC_END, REC_PAGES = 0, 2           # docs/savestate.md, guest.bin's records
HEADER = 0x18                       # magic, version, frame, image hash


def die(msg):
    print("scene-sweep: " + msg, file=sys.stderr)
    sys.exit(2)


# --- code.elf -------------------------------------------------------------------------------
class Elf:
    def __init__(self, path):
        with open(path, "rb") as f:
            self.data = f.read()
        d = self.data
        if d[:4] != b"\x7fELF" or d[4] != 1:
            die(path + " is not an ELF32 file")
        phoff, = struct.unpack_from("<I", d, 0x1C)
        phnum, = struct.unpack_from("<H", d, 0x2C)
        self.segs = []
        for i in range(phnum):
            p = struct.unpack_from("<8I", d, phoff + 32 * i)
            if p[0] == 1:   # PT_LOAD: offset, vaddr, filesz
                self.segs.append((p[2], p[1], p[4]))

    def read(self, va, n):
        for base, off, size in self.segs:
            if base <= va and va + n <= base + size:
                return self.data[off + va - base:off + va - base + n]
        die("0x%08x+%d is not in the image's file bytes" % (va, n))

    def u32(self, va):
        return struct.unpack("<I", self.read(va, 4))[0]


def entrance_table(elf):
    """[(entrance, scene)] for every entrance (count from the table's end, SCENES - 8: the
    word pair there is no entry; ASSUMPTION: the entrances end where the next table's literal
    0x0054547C begins; flips if an entrance above 1584 is ever reached)."""
    for pool, want in POOLS.items():
        got = elf.u32(pool)
        if got != want:
            die("the literal at 0x%08x is 0x%08x, not 0x%08x: another image" % (pool, got, want))
    n = (SCENES - 8 - ENTRANCES) // 4
    return [(i, struct.unpack("<b", elf.read(ENTRANCES + 4 * i, 1))[0]) for i in range(n)]


def first_entrances(elf):
    """{scene: (first entrance, count)} for the scenes the scene table has."""
    scenes = (SCENES_END - SCENES) // SCENE_SIZE
    out = {}
    for e, s in entrance_table(elf):
        if 0 <= s < scenes:
            first, n = out.get(s, (e, 0))
            out[s] = (first, n + 1)
    return out


# --- guest.bin ------------------------------------------------------------------------------
def records(blob):
    """[(type, payload offset, payload size)] of a guest.bin, checked to END."""
    if blob[:8] != b"OOT3DSST":
        die("not a guest state (magic)")
    at, out = HEADER, []
    while True:
        if at + 8 > len(blob):
            die("guest.bin ends without END")
        t, n = struct.unpack_from("<II", blob, at)
        if at + 8 + n > len(blob):
            die("record at 0x%x runs past the file" % at)
        out.append((t, at + 8, n))
        at += 8 + n
        if t == REC_END:
            return out


def page_of(blob, addr):
    """(file offset of addr, None) inside a PAGES run, or (None, END record offset)."""
    for t, off, n in records(blob):
        if t == REC_PAGES:
            start, = struct.unpack_from("<I", blob, off)
            if start <= addr < start + n - 4:
                return off + 4 + addr - start, None
        elif t == REC_END:
            return None, off - 8


def patch_blob(blob, writes):
    """blob with each (address, bytes) written into its PAGES run; a page the state did not
    store (all zero) gets a PAGES record of its own before END (a load reads PAGES records in
    any order, docs/savestate.md)."""
    b = bytearray(blob)
    for addr, data in writes:
        if (addr % PAGE) + len(data) > PAGE:
            die("a write across a page boundary: 0x%08x+%d" % (addr, len(data)))
        at, end = page_of(bytes(b), addr)
        if at is None:
            page = addr & ~(PAGE - 1)
            rec = struct.pack("<III", REC_PAGES, 4 + PAGE, page) + bytes(PAGE)
            b[end:end] = rec
            at, end = page_of(bytes(b), addr)
        b[at:at + len(data)] = data
    return bytes(b)


def peek_blob(blob, addr, n):
    at, _ = page_of(blob, addr)
    if at is None:
        return bytes(n)   # not stored: an all-zero page
    return blob[at:at + n]


def find_play(blob):
    """Play-state candidates: P with P+4 the play's main 0x0045238C (stored by the play's init
    0x00449420 into its r0 + 4 at 0x00449878; the main calls the scene-change step 0x002E2E60 at
    0x00452428) and P+8 0x0044E290 (the game-state setup's, 0x004355A4). ASSUMPTION: no other
    heap word pair matches; flips if find-play names more than one (`run` refuses that)."""
    hits = []
    for t, off, n in records(blob):
        if t != REC_PAGES:
            continue
        start, = struct.unpack_from("<I", blob, off)
        body = blob[off + 4:off + n]
        for m in re.finditer(re.escape(struct.pack("<II", 0x0045238C, 0x0044E290)), body):
            if m.start() % 4 == 0 and m.start() >= 4:
                hits.append(start + m.start() - 4)
    return hits


def load_state(d):
    with open(os.path.join(d, "guest.bin"), "rb") as f:
        return f.read()


def patch_state(src, dst, play, entrance):
    """dst := a copy of the state dir src whose game changes to `entrance` on its next frame.
    dst may not be src, lie inside it or hold it, and an existing dst is replaced only when it is itself a
    state dir (holds guest.bin): a mistyped dst is refused, never removed."""
    rs, rd = os.path.realpath(src), os.path.realpath(dst)
    if rd == rs or rd.startswith(rs + os.sep) or rs.startswith(rd + os.sep):
        die("the patched state %s would overwrite its source %s" % (dst, src))
    if os.path.lexists(dst):
        if not os.path.isfile(os.path.join(dst, "guest.bin")) or os.path.islink(dst):
            die("%s exists and is not a state dir: refusing to replace it" % dst)
        shutil.rmtree(dst)
    shutil.copytree(src, dst, symlinks=True)
    blob = patch_blob(load_state(src), [(play + NEXT, struct.pack("<h", entrance)),
                                         (play + TRIGGER, struct.pack("<b", TRIGGER_GO))])
    with open(os.path.join(dst, "guest.bin"), "wb") as f:
        f.write(blob)


# --- the runs -------------------------------------------------------------------------------
def env_paths():
    build = os.environ.get("BUILD", os.path.join(ROOT, "build"))
    rom = os.environ.get("ROM", os.path.join(
        ROOT, "Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci")
        + ":0x2fd800:0x1c00c3f0")
    if not os.path.isfile(rom.rsplit(":", 2)[0]):
        common = subprocess.run(["git", "-C", ROOT, "rev-parse", "--path-format=absolute",
                                 "--git-common-dir"], capture_output=True, text=True).stdout.strip()
        main = os.path.dirname(common) if common else ROOT
        rom = os.path.join(main, os.path.basename(rom.rsplit(":", 2)[0])) + ":0x2fd800:0x1c00c3f0"
    if not os.path.isfile(rom.rsplit(":", 2)[0]):
        die("no ROM at " + rom.rsplit(":", 2)[0] + " (set ROM=<file>:<offset>:<size>)")
    for f in ("guest/guest", "import/code.elf", "pica-replay"):
        if not os.path.exists(os.path.join(build, f)):
            die("missing " + os.path.join(build, f))
    return build, rom


def guest(build, rom, seconds, log, *opts, script=VILLAGE_INPUT):
    """One run of the real program through tools/run-guest.sh; its exit code."""
    with open(log, "wb") as out:
        return subprocess.run(["sh", os.path.join(ROOT, "tools/run-guest.sh"),
                               os.path.join(build, "import/code.elf"), str(seconds),
                               os.path.join(build, "guest/guest"), "--romfs", rom,
                               "--input-script", script if os.path.isabs(script)
                               else os.path.join(ROOT, script),
                               *opts], stdout=out, stderr=subprocess.STDOUT, cwd=ROOT).returncode


def first_line(path, pattern):
    """The first line matching pattern (bytes regex) in the file, decoded, or None."""
    rx = re.compile(pattern)
    if not os.path.isfile(path):
        return None
    with open(path, "rb") as f:
        for line in f:
            if rx.search(line):
                return line.decode("latin1").rstrip("\n")
    return None


def copy_save(src, dst):
    """The save files of src (its savedata/ when it has one, else its own files) copied into
    dst/savedata/, where the game opens /system.dat, /save00.bin ...; src is only read."""
    if not os.path.isdir(src):
        die("save dir %s is not a directory" % src)
    inner = os.path.join(src, "savedata")
    files = inner if os.path.isdir(inner) else src
    names = [n for n in sorted(os.listdir(files)) if os.path.isfile(os.path.join(files, n))]
    if not names:
        die("save dir %s holds no files" % src)
    os.makedirs(os.path.join(dst, "savedata"), exist_ok=True)
    for n in names:
        shutil.copyfile(os.path.join(files, n), os.path.join(dst, "savedata", n))


META = ("save", "input", "frame", "pica")


def read_meta(work):
    """<work>/base.meta (key TAB value lines) with the village base's values for what it lacks
    (a work dir made before the file existed)."""
    m = {"save": "", "input": VILLAGE_INPUT, "frame": str(BASE_FRAME), "pica": "ok"}
    path = os.path.join(work, "base.meta")
    if os.path.isfile(path):
        with open(path) as f:
            for line in f:
                k, _, v = line.rstrip("\n").partition("\t")
                if k in META:
                    m[k] = v
    if not m["frame"].isdigit():
        die("base.meta in %s: frame %r is not a number" % (work, m["frame"]))
    return m


def write_meta(work, m):
    with open(os.path.join(work, "base.meta"), "w") as f:
        for k in META:
            f.write("%s\t%s\n" % (k, m[k]))


def cmd_base(work, save=None, script=None, frame=None):
    work = os.path.abspath(work)
    build, rom = env_paths()
    m = {"save": os.path.abspath(save) if save else "", "input": script or VILLAGE_INPUT,
         "frame": str(frame if frame is not None else BASE_FRAME), "pica": "ok"}
    if m["input"] != VILLAGE_INPUT:   # kept repo-relative when it lies in the repo
        m["input"] = os.path.abspath(m["input"])
        if m["input"].startswith(ROOT + os.sep):
            m["input"] = os.path.relpath(m["input"], ROOT)
    if not os.path.isfile(m["input"] if os.path.isabs(m["input"])
                          else os.path.join(ROOT, m["input"])):
        die("no input script " + m["input"])
    base_frame = int(m["frame"])
    os.makedirs(work, exist_ok=True)
    for d in ("base.state", "base.cap", "base.save"):
        shutil.rmtree(os.path.join(work, d), ignore_errors=True)
    for f in ("renderer.bin", "base.meta"):
        if os.path.lexists(os.path.join(work, f)):
            os.remove(os.path.join(work, f))
    os.makedirs(os.path.join(work, "base.save"))
    if m["save"]:
        copy_save(m["save"], os.path.join(work, "base.save"))
    code = guest(build, rom, 1200, os.path.join(work, "base.log"),
                 "--save-dir", os.path.join(work, "base.save"), "--frames", str(base_frame + 1),
                 "--capture", os.path.join(work, "base.cap"),
                 "--state-save-at", str(base_frame), os.path.join(work, "base.state"),
                 script=m["input"])
    if code != 4 or not os.path.isfile(os.path.join(work, "base.state/guest.bin")):
        die("the base run ended %d without its state: %s/base.log" % (code, work))
    with open(os.path.join(work, "base.dig"), "wb") as out:
        code = subprocess.run([os.path.join(build, "pica-replay"), "digest",
                               os.path.join(work, "base.cap"), "--save", str(base_frame),
                               os.path.join(work, "renderer.bin")],
                              stdout=out, stderr=subprocess.STDOUT).returncode
    if code != 0 or not os.path.isfile(os.path.join(work, "renderer.bin")):
        stop = first_line(os.path.join(work, "base.dig"), rb"^pica: STOP ")
        if stop is None:   # not a renderer STOP: a tool failure, never turned into a row
            die("pica-replay digest --save ended %d: %s/base.dig" % (code, work))
        if os.path.lexists(os.path.join(work, "renderer.bin")):
            os.remove(os.path.join(work, "renderer.bin"))
        m["pica"] = stop
        print("scene-sweep: the renderer stops before frame %d (%s): no renderer.bin, runs make "
              "no recording" % (base_frame, stop))
    write_meta(work, m)
    shutil.rmtree(os.path.join(work, "base.cap"))   # 2.7 GB; the state and renderer.bin suffice
    print("scene-sweep: base ready in " + work)


def classify(code, glog, end_bin, pcode, plog, entrance, base_entrance):
    """A run's (guest, pica, loaded) from its files; only a run that shows each success by its own
    evidence reads END / END / yes:
      guest   its first `guest: STOP`/`FAIL` line; END only for exit 4 with `guest: END after`;
              else `exit <code>` (137: the time limit, 139: a fault with no STOP line).
      pica    its first `pica: STOP` line; END only for exit 0 with `pica: END after`; `-` when
              nothing was replayed (pcode None), `timeout` (pcode "timeout"), else `no END (n)`.
      loaded  `-` without an end state; `same` when the entrance is the base state's own (its SAVE
              word cannot tell a change from none); `yes` when SAVE word 0 is the entrance and its
              page is stored; else LOST."""
    g = first_line(glog, rb"^guest: (STOP|FAIL) ")
    if g is None:
        g = "END" if code == 4 and first_line(glog, rb"^guest: END after ") else "exit %d" % code
    loaded = "-"
    if end_bin is not None and os.path.isfile(end_bin):
        with open(end_bin, "rb") as f:
            blob = f.read()
        at, _ = page_of(blob, SAVE)
        now = struct.unpack_from("<I", blob, at)[0] if at is not None else None
        if entrance == base_entrance:
            loaded = "same"
        else:
            loaded = "yes" if now == entrance else "LOST"
    if pcode is None:
        p = "-"
    elif pcode == "timeout":
        p = "timeout"
    else:
        p = first_line(plog, rb"^pica: STOP ")
        if p is None:
            p = "END" if pcode == 0 and first_line(plog, rb"^pica: END after ") else \
                "no END (%s)" % pcode
    return g, p, loaded


def one_scene(build, rom, work, play, scene, entrance, frames, base_entrance, meta):
    """One run's row (a tuple of strings); its files under <work>/e<entrance>/, the recording
    removed once replayed. Any failure of the run itself becomes the row's guest column."""
    try:
        return run_one(build, rom, work, play, scene, entrance, frames, base_entrance, meta)
    except BaseException as e:   # die() is SystemExit; a pool worker must still give a row
        return ("%d" % scene, "%d" % entrance, "sweep error: %s" % (e,), "-", "-")


def run_one(build, rom, work, play, scene, entrance, frames, base_entrance, meta):
    d = os.path.join(work, "e%04d" % entrance)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    state = os.path.join(d, "start.state")
    patch_state(os.path.join(work, "base.state"), state, play, entrance)
    save = tempfile.mkdtemp(prefix="save.", dir=d)
    last = int(meta["frame"]) + frames
    pica = meta["pica"] == "ok"   # else no renderer.bin: nothing to replay a recording against
    try:
        code = guest(build, rom, 120 + frames // 10, os.path.join(d, "guest.log"),
                     "--save-dir", save, "--frames", str(last), "--state-load", state,
                     *(("--capture", os.path.join(d, "cap")) if pica else ()),
                     "--state-save-at", str(last - 1), os.path.join(d, "end.state"),
                     script=meta["input"])
    finally:
        shutil.rmtree(save, ignore_errors=True)
    shutil.rmtree(state, ignore_errors=True)
    pcode, plog = None, os.path.join(d, "pica.log")
    if os.path.isdir(os.path.join(d, "cap")):
        with open(plog, "wb") as out:
            try:
                pcode = subprocess.run([os.path.join(build, "pica-replay"), "digest",
                                        os.path.join(d, "cap"), "--load",
                                        os.path.join(work, "renderer.bin")],
                                       stdout=out, stderr=subprocess.STDOUT,
                                       timeout=1800).returncode
            except subprocess.TimeoutExpired:
                pcode = "timeout"
        shutil.rmtree(os.path.join(d, "cap"), ignore_errors=True)
    g, p, loaded = classify(code, os.path.join(d, "guest.log"),
                            os.path.join(d, "end.state", "guest.bin"), pcode, plog, entrance,
                            base_entrance)
    shutil.rmtree(os.path.join(d, "end.state"), ignore_errors=True)
    return ("%d" % scene, "%d" % entrance, g, p, loaded)


def cmd_run(work, frames, only, jobs, every):
    work = os.path.abspath(work)
    build, rom = env_paths()
    meta = read_meta(work)
    for f in ("base.state/guest.bin",) + (("renderer.bin",) if meta["pica"] == "ok" else ()):
        if not os.path.isfile(os.path.join(work, f)):
            die("no %s in %s: run `scene-sweep.py base %s` first" % (f, work, work))
    base = load_state(os.path.join(work, "base.state"))
    plays = find_play(base)
    base_entrance, = struct.unpack("<I", peek_blob(base, SAVE, 4))
    if len(plays) != 1:
        die("the base state has %d play-state candidates, want 1" % len(plays))
    elf = Elf(os.path.join(build, "import/code.elf"))
    firsts = first_entrances(elf)
    scenes = sorted(firsts) if only is None else sorted(set(only))
    for s in scenes:
        if s not in firsts:
            die("scene %d has no entrance" % s)
    if every:   # every entrance of those scenes, not only the first
        units = [(s, e) for e, s in entrance_table(elf) if s in scenes]
    else:
        units = [(s, firsts[s][0]) for s in scenes]
    out = os.path.join(work, "sweep.tsv")
    with open(out + ".part", "w") as part:   # each row as it comes, kept if the sweep is cut
        def unit(u):
            r = one_scene(build, rom, work, plays[0], u[0], u[1], frames, base_entrance, meta)
            part.write("\t".join(r) + "\n")
            part.flush()
            return r
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            rows = list(pool.map(unit, units))
    with open(out, "w") as f:
        for r in rows:
            f.write("\t".join(r) + "\n")
    os.remove(out + ".part")
    for r in rows:
        print("\t".join(r))
    cmd_report(work)


def strip_frame(line):
    """A STOP line without its frame number, so the same stop in two scenes groups as one."""
    return re.sub(r" frame \d+", "", line)


def cmd_report(work):
    rows = []
    with open(os.path.join(work, "sweep.tsv")) as f:
        for line in f:
            rows.append(line.rstrip("\n").split("\t"))
    groups = {}
    for scene, entrance, g, p, loaded in rows:
        key = ("guest", strip_frame(g)) if g != "END" else ("pica", strip_frame(p))
        mark = "" if loaded == "yes" else "(" + loaded + ")"
        groups.setdefault(key, []).append("%s/%s%s" % (scene, entrance, mark))
    for (side, line), where in sorted(groups.items(), key=lambda kv: (-len(kv[1]), kv[0])):
        print("%s\t%s\t%d\t%s" % (side, line, len(where), " ".join(where)))
    lost = sum(1 for r in rows if r[4] != "yes")
    stops = sum(1 for r in rows if r[2] != "END" or r[3] not in ("END", "-"))
    print("summary scenes %d loaded %d lost %d with-stop %d" % (len(rows), len(rows) - lost, lost,
                                                                  stops))


def main(argv):
    if len(argv) < 2:
        die(USAGE)
    cmd, a = argv[1], argv[2:]
    if cmd == "entrances" and len(a) == 1:
        firsts = first_entrances(Elf(a[0]))
        for s in sorted(firsts):
            print("scene\t%d\t%d\t%d" % (s, firsts[s][0], firsts[s][1]))
        print("summary scenes %d entrances %d" % (len(firsts), len(entrance_table(Elf(a[0])))))
    elif cmd == "base" and len(a) >= 1:
        save = script = frame = None
        rest = a[1:]
        while rest:
            if len(rest) < 2:
                die(USAGE)
            if rest[0] == "--save":
                save = rest[1]
            elif rest[0] == "--input":
                script = rest[1]
            elif rest[0] == "--frame" and rest[1].isdigit() and int(rest[1]) > 0:
                frame = int(rest[1])
            else:
                die(USAGE)
            rest = rest[2:]
        cmd_base(a[0], save, script, frame)
    elif cmd == "find-play" and len(a) == 1:
        for p in find_play(load_state(a[0])):
            print("0x%08x" % p)
    elif cmd == "patch" and len(a) == 4:
        patch_state(a[0], a[1], int(a[2], 0), int(a[3], 0))
    elif cmd == "peek" and len(a) in (2, 3):
        print(peek_blob(load_state(a[0]), int(a[1], 0), int(a[2], 0) if len(a) == 3 else 4).hex())
    elif cmd == "run" and len(a) >= 1:
        frames, only, every, rest = 300, None, False, a[1:]
        jobs = max(1, (os.cpu_count() or 2) // 2)
        while rest:
            if rest[0] == "--frames" and len(rest) > 1:
                frames = int(rest[1])
            elif rest[0] == "--only" and len(rest) > 1:
                only = [int(x, 0) for x in rest[1].split(",")]
            elif rest[0] == "--jobs" and len(rest) > 1:
                jobs = int(rest[1])
                if jobs < 1:
                    die(USAGE)
            elif rest[0] == "--every":
                every, rest = True, rest[1:]
                continue
            else:
                die(USAGE)
            rest = rest[2:]
        cmd_run(a[0], frames, only, jobs, every)
    elif cmd == "report" and len(a) == 1:
        cmd_report(a[0])
    else:
        die(USAGE)


if __name__ == "__main__":
    main(sys.argv)
