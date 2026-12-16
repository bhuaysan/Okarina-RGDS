#!/usr/bin/env python3
"""The scene sweep (ROADMAP item 132, sweep a): every scene loaded by the game's own entrance
number, a few seconds each, then replayed; the guest's and the renderer's STOP lines by scene.

  python3 tools/scene-sweep.py entrances <code.elf>
  python3 tools/scene-sweep.py base <work> [--save <dir> --input <file> --frame <n>]
                                                  (default: the village run, ~3 minutes)
  python3 tools/scene-sweep.py find-play <state-dir> [<code.elf>]
  python3 tools/scene-sweep.py patch <state-in> <state-out> <play> <entrance> [--age A --time T]
                                                  [--cutscene N]
  python3 tools/scene-sweep.py peek <state-dir> <address> [<length>]
  python3 tools/scene-sweep.py run <work> [--frames K] [--only S,S..] [--jobs J] [--every]
                                          [--age child|adult] [--time day|night|<0..0xffff>]
                                          [--cutscene N | --cutscenes] [--random SEED]
  python3 tools/scene-sweep.py report <work>
  python3 tools/scene-sweep.py spawn <work> [--frames K] [--host-frames K] [--only ID,ID..]
                                            [--entrances E,E..] [--jobs J]
  python3 tools/scene-sweep.py spawn-report <work>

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
as if Link had walked into an exit (a grotto also gets the place its exit leads back to, as from a
hole: return_writes). One run per scene, with that scene's first entrance (or, with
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
With --age / --time (item 149) each run's state also gets the time of day in its save block (TIME
and NIGHT below: day 0x8000, night 0, or a raw TIME) and Link's age in the play state's AGE_NEXT
(child 1, adult 0), which the scene change copies into the save block's AGE, so
the scene loads the setup of that variant; the base's own value stands for an option left out,
and a base whose save block would make the game ignore them is refused. Since item 149 a row has
three more columns:
  ...  variant(`<age>/<time> setup <n>`: what the run asked for and the setup index it should
       give)  seen(`setup=<n> age=<a> time=0x<t>` read from the end state, or `-`)  setup(<n>)
The scene column is the scene the game loads: the scene byte of ENTRANCES[entrance + setup]
(site 0x00448F28 adds the setup index to the entrance number; 0/1 child day/night, 2/3 adult
day/night, SAVE + 0x14E8, the `seen` setup), not that of ENTRANCES[entrance]. The setup column is
the one used for it: the end state's (the game's own rule wins where it overrides the variant's,
e.g. scene 81 for a child, 0x0044873C), else the variant's (or the base's) expected one; `?` is a
scene past the table. `--only S` selects by that same scene, computed with the expected setup
(the base's, or the variant's): the first entrance whose ENTRANCES[e + setup] is S (every such one
with --every); a run whose end state shows another setup still gets the scene it loaded in the
row. `report` still reads the 5- and 7-column rows of before (the scene column of those is from the
entrance alone).
With --cutscene N (0..15, not 13) or --cutscenes (every one a scene has) the runs load the scenes'
cutscene setups (setup 4 + N, the game's cutscene index 0xFFF0 + N; see CUTSCENE below): the
state's NEXT_CUTSCENE (SAVE + 0x15A0) gets 0xFFF0 + N, which the play state's init copies into
SAVE + 8 and turns into the setup. Which setups a scene has is read from its scene file in the
RomFS at run time (the alternate-header command, ALT_CMD below; offsets and types only), and each
(scene S, setup k) pair runs from the first entrance e whose ENTRANCES[e .. e + k] all name S (with
--every: every such e). Such a row's variant reads `<age>/<time> cutscene N setup <4 + N>`, its
scene and setup columns the pair asked for (a cutscene that ends moves the game on: the end
state's `seen` and a LOST then say so, and `report` lists the row as `other`), and `report` names
its place `<scene>/<entrance>@<setup>`. A pair no entrance reaches is named on stderr.
`report` groups the rows by STOP line, then counts per variant the rows whose end state holds the
expected setup and lists the others (`report` still reads a 5-column sweep.tsv of before).
Round 239 (item 134): a fault's row reads `guest: STOP data abort at pc ...` (svc.cpp). From the
100 % base, child/day, three pcs, each the game's own read of ROM data the sweep's forced
(entrance, setup) pair makes it read, nothing of the port's missing (evidence: code.elf
disassembly, the RomFS tree, the scene files' header commands, the state at the fault):
- pc 0x002E4DFC (lr 0x00449190), address 0x10, scenes 101-110 (and 111 past the table): the
  scene command loop (0x002E4DE4) reads the scene file's header at [play + 0x110] = 0x10, a
  file base of null plus the 0x10-byte file header; the scene table names `rom:/scene/<name>_info.zsi`
  files the retail RomFS does not hold (the debug scenes; `romtool tree`), and the game looks
  them up in the RomFS image itself (OpenFileDirectly of the whole image, A47): no service call.
- pc 0x00256C4C (lr 0x002E4E2C), address 0x8, scenes 7 (1258-1261) and 68 (718-721), and
  pc 0x00256C34, a wild address, scene 87 (1548-1551, child only): the spawn command
  (0x00256BD8) indexes the setup's entrance list by ENTRANCES[e].byte1 with no bound; that
  spawn (3, 1, 9) is past the list (2, 1, 9 entries; scene 87's adult/day header has 10), so
  the actor id is read from beyond the spawn list and the actor table's +0x14 pointer for it
  (table 0x0050CD84, 32 bytes an id) is null, or the list entry itself is out of memory.
ASSUMPTION: the game never pairs those entrances with these setups (a cutscene setup or the
other age loads them, or they are unused); flips if a play-through reaches one of them in a
setup 0-3 the sweep forces - then the port lacks something and the row is a real stop.
Round 257 (item 149): `run --cutscenes --every` from the 100 % base, adult and child, 1120 runs
each: END 746 / 747, LOST 0, every END row's end state holds the setup asked for. 362 / 364 data
aborts, nearly all at entrances that are not a group's first (the forced (entrance, setup) pairs of
round 239, e.g. pc 0x00256C4C lr 0x00379060, the spawn command of an alternate header); at a
group's first entrance: scene 89 setup 5 (pc 0x00478340) and setup 6 (exit 137, the time limit),
scene 99 setup 5 adult (pc 0x003513F4), setup 4 child (pc 0x0024AF54), setup 8 adult (pc
0x0011800C), and scene 107 setup 7 `pica: STOP LIGHT0_XY`; elsewhere `guest: STOP ConnectToPort
'err:f'` (adult 99/1226-1229 setup 4, child 85/1091 setup 7).
Round 274 (item 153 e): `--cutscenes` forms only pairs a group-first entrance reaches (group_starts,
cutscene_units); from the 100 % base, day, each age in its own work dir, --every: 142 runs an age,
13 (scene, setup) pairs no group reaches named on stderr. Adult: END 120, LOST 22, data aborts 19,
exit 137 2, err:f 1, pica STOP LIGHT0_XY 1 (107/1577 setup 7); child: END 121, LOST 21, data aborts
19, exit 137 2, err:f 0, the same LIGHT0_XY. Data aborts by pc, adult / child: 0x00256C4C
(lr 0x00379060) 10 / 9 (81/634, 92/489, 99/1226, 99/1368, 89/980, setups 4-8), 0x00256C34 0 / 3
and 0x00256C48 1 / 1 (wild addresses); 0x0044EBA8 2 / 2 (92/489 setup 5, 99/1368 setup 7);
0x00478340 2 / 2 (89/270, 89/980 setup 5); 0x0011800C 1 / 0 (99/343 setup 8); 0x003513F4 1 / 0
(99/343 setup 5); 0x0024AF54 0 / 1 (99/343 setup 4); 0x00379028 1 / 0; 0x004645A8 1 / 1 (67/800
setup 7). Exit 137: 89/270 and 89/980 setup 6, both ages. Round 257 had 1120 runs an age and
362 / 364 data aborts: the forced pairs are gone, every row left is at a group-first entrance.
Round 275 (item 153 c): scene 89's setups 5 and 6 are game-own rows (GAME_OWN below): a row whose
(scene, setup) and guest result match an entry reads `game-own (<the result>): <why>`; any other
result of the pair stays as it is.
Round 281 (item 153 d): a change of the entrance table's spawn byte inside a run of one scene starts
a group too (group_starts, entrance_spawns): every pair that formed only because an exit list
does not name the next group's first entrance read a spawn index past its setup's entrance list.
Gone from `--cutscenes --every` (142 -> 110 runs an age, the 13 unreached pairs the same): 81/634,
92/489, 99/1226, 99/1368, 89/980, 93/940, 67/800 and 67/1420, with them the spawn-command aborts
(pc 0x00256C4C lr 0x00379060, 0x00256C34, 0x00256C48, 0x00379028), 0x0044EBA8, 0x004645A8 and
the err:f of 99/1226; each of those (scene, setup) pairs still runs from the scene's first group.
Scene 99 (from 343) setup 4 for a child and setups 5 and 8 for an adult are game-own rows (GAME_OWN:
a cutscene of the other age).
Measured (round 282, from the 100 % base, day, --every, each age in its own work dir): 110 runs an
age, 13 pairs unreached, as computed. Adult: guest END 106, game-own 4 (89/270 setups 5 and 6,
99/343 setups 5 and 8), pica END 105 and `pica: STOP LIGHT0_XY` 1 (107/1577 setup 7); child: guest
END 107, game-own 3 (89/270 setups 5 and 6, 99/343 setup 4), the same LIGHT0_XY. No data abort,
exit 137 or err:f is left that is not a game-own row: round 274's 19 data aborts, 2 exit 137 and
the err:f are gone, END 120 / 121 became 106 / 107 of 110 runs.
With --random SEED (0..999999999; item 149, step 2) each run is played, not idled: from 30 frames
after the base frame (RANDOM_START) to its last, an input script made from (SEED, scene, entrance,
setup) alone (random_script; the scene and setup the row names, before the run) holds the circle
pad in one direction for 0.5-4 s at a time and presses B, A, R, L, L+B, a held B, X and Y in
between - never START, SELECT or HOME, so no run sits in a pause menu, and no TOUCH (the bottom
screen's buttons open the item and map screens). It is written to the run's dir as
<work>/e<entrance>/input.random, and the state's HID record is made that of a run started with
that script, none of its lines held yet (with_script: lines, cursor, no anchors, the script's
hash as runtime/hle/ipc_hid.cpp script_hash computes it; the HIDANCHOR records dropped), so the
load accepts it. The row's variant reads `... random SEED setup <n>`; a row replays exactly from
`run <work> --only <scene> [--every] --random SEED --frames K` with the same options and base.
ASSUMPTION: the runtime hashes a script as script_hash here does; flips if a --random run's
guest column reads `guest: FAIL state-load: ... saved with another --input-script` (the check's
case "script_hash is the runtime's" holds the value a real state stored).
Round 258: `run --every --random 1 --frames 1800` from the 100 % base, adult (1578 runs) and child
(1580), against the idle sweep (300 frames) of the same build: every row's guest and pica result
the same (no new STOP, data abort or exit 137); LOST 584 / 551 against 54 / 54 idle - Link walks
out of the scene, so with --random a LOST row is mostly a left scene, not a failed load.
`spawn <work>` (item 149, step 3; the ASSUMPTIONs at ACTOR_TABLE) puts every actor id of the game's
table in a room once: ids with a profile and not Link's (426 of 475; 44 null, 5 Link), each by the
game's own pending-spawn list (count P + 0x5C03, list pointer P + 0x5C10, entry at Link + 80 in x,
params 0) in a host room whose object slots hold the id's object. Hosts: the base, then entrances
chosen greedily over a guest-only pass of every entrance of scenes 0-100 (300 frames each, cached in
<work>/spawn/hosts.tsv), each repeated with recording (<work>/spawn/h<e>/ end state and renderer.bin)
and kept only when guest and pica end END and the end state can take an entry. Each spawn runs
--frames K (default 300) from the host's end state, recorded and replayed against its renderer.bin.
Rows (<work>/spawn.tsv): id, host (entrance | base | o<object> | nohost), guest, pica, present (yes:
actors of the id outnumber the host's own at the end; gone: none more - died or the spawn returned
null, which cannot be told apart; pending: the count was never taken, tried on up to three hosts; -:
no end state), object, class. An id no host room holds goes the object route (item 154; the
ASSUMPTION at OBJECT_SLOT_COUNT): its object put into the base's next slot as the room load's
object-list handler does, the base run --host-frames recorded and replayed (<work>/spawn/o<obj>/),
kept when both sides end END and the slot reads loaded; its class `objlist:<n> placed:<m>` counts
the (file, setup) object lists naming the object and the actor lists placing the id in the RomFS's
scene and room files (places; the ASSUMPTION at ACTOR_CMD); a refused route leaves `nohost:<why>`.
A data abort's class is SPAWN_VERDICTS' (`open` for a pc not there), then ` retry:` with the guest
result of up to three spawns in the same host with the params the game's lists give the id (the
most frequent first). `spawn-report` groups the guest aborts by pc with their class (the table's
as it is now, else the row's) and lists the object route's ids.
Round 260: from the 100 % base (adult, day), 62 hosts (base and 61 entrances), 426 ids: 378 hosted
(base 112), 48 `nohost` (ids 18 29 36 41 51 53 56 66 74 79 90 91 114 124 125 130 153 154 164 165 166
171 182 198 222 223 224 225 237 238 241 256 299 300 309 310 317 318 351 352 364 369 372 374 386 397
432 449: their object is in no room's slots), guest END 364 / 14 data aborts, pica END 370 / 8 `no
END (2)` (the replay of the capture of a run that aborted; no renderer STOP), present yes 276, gone
88, pending 0, a second stage-2 pass over the cached hosts gave a byte-identical spawn.tsv. Aborts (pc, id, host), not
classified: 0x00000000 179 (e309); 0x0011a3bc 233 (e1040); 0x0016bf0c 103 (e9); 0x00179658 341
(base); 0x001a2514 226 (e358); 0x0020a79c 162 (e770); 0x002478f8 105 (e358); 0x0024a0a0 163
(e754); 0x0029293c 367 (base); 0x002a40c4 350 (e1052); 0x002a5b0c 59 (base); 0x0031cbd8 186
(e766); 0x00358f04 403 (base); 0x003e70d4 446 (base).
Round 261 (item 154), the same base and hosts: every id hosted (the 48 by the object route, 43
objects; 6 of them in no object list: ids 79 124 125 130 238 309), guest END 408 / 18 data aborts,
pica END 417 / one STOP, present yes 313, gone 95. The aborts by SPAWN_VERDICTS: own:parent 103 162
163 171 186 226 350 367; own:params 53 105 179 233 (each retry with the game's params END); own:paths
59 (retry END); own:child 341; own:object 403; own:target 446; own:setup 369; open:unspawned 130.
Open: id 310 by the object route (object 293) ends `pica: STOP FACECULLING_CONFIG (0x040)` - a
culling mode the renderer does not take, a port gap left for a renderer round.
Nothing here writes outside <work>; the ROM range is ROM (as tools/state-same.sh) and the
binaries BUILD (default build).
"""
import hashlib
import math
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

# ASSUMPTION: the USA Rev 1, EUR and JPN builds are one program whose data addresses are the same
# and whose code moved in bands (docs/spikes/S38-regions.md; `tools/region-match.py <us.elf>
# <other.elf> --facts` prints each US fact's place in the other image). BANDS holds, per region,
# (first, last, delta): a US code address from the band's first to its last matched function start
# (plus its word) lies delta bytes away in that region. An address in a gap between two bands is in
# no band: the translation gives None, never a guess. The region is told by matching, not by a hash:
# the one whose translated literal pools read as the tables' addresses (`detect_region`); flips if
# a fourth build exists or a band edge between two matched seeds proves different.
TEXT = (0x00100000, 0x004CA000)   # .text; a key or value in it is a code address, any other is not
BANDS = {
    "usa": [(0, 0xFFFFFFFF, 0)],
    "eur": [(0, 0x00419E18, 0), (0x0041A148, 0x0043657C, 36), (0x00436808, 0x004A5150, 32),
            (0x004A5B90, 0xFFFFFFFF, 0)],
    "jpn": [(0, 0x002B6C00, 0), (0x002B7498, 0x00377D38, -1256), (0x00378240, 0x00419E18, 0),
            (0x0041A148, 0x004A5150, -40), (0x004A5B90, 0xFFFFFFFF, 0)],
}
REGION = "usa"   # the region of the image in use (use_region sets it); find_play reads it


def to_region(addr, region=None):
    """The address in `region` of the US code address `addr`, or None in a band gap."""
    for first, last, delta in BANDS[region or REGION]:
        if first <= addr <= last + 3:
            return addr + delta
    return None


def to_us(pc, region=None):
    """The US code address of `pc`, a code address of `region`'s image, or None in a band gap."""
    for first, last, delta in BANDS[region or REGION]:
        if first + delta <= pc <= last + delta + 3:
            return pc - delta
    return None


def region_pools(table, region):
    """`table` (US address -> expected word) as `region`'s image holds it: a key or a value in
    .text is a code address and moves; None when one is in a band gap."""
    out = {}
    for at, want in table.items():
        k = to_region(at, region) if TEXT[0] <= at < TEXT[1] else at
        v = to_region(want, region) if TEXT[0] <= want < TEXT[1] else want
        if k is None or v is None:
            return None
        out[k] = v
    return out


def detect_region(elf, pools):
    """The region whose translation of `pools` reads as expected in `elf` (cached on it), or None."""
    if not hasattr(elf, "regions"):
        elf.regions = {}
    key = id(pools)
    if key not in elf.regions:
        found = None
        for r in BANDS:
            tr = region_pools(pools, r)
            if tr is not None and all(elf.has(a, 4) and elf.u32(a) == w for a, w in tr.items()):
                found = r
                break
        elf.regions[key] = found
    return elf.regions[key]


def use_region(elf, pools):
    """Sets REGION from `elf` (its pools, as POOLS or SCENE_POOLS); an image that is none of the
    three is refused, naming the first US pool that differs."""
    global REGION
    r = detect_region(elf, pools)
    if r is None:
        for pool, want in pools.items():
            got = elf.u32(pool)
            if got != want:
                die("the word at 0x%08x is 0x%08x, not 0x%08x: another image" % (pool, got, want))
        die("the image's literal pools match no known region (usa, eur, jpn): another image")
    REGION = r
    return r

# ASSUMPTION: the addresses below are those of the USA Rev 1 code.elf (the literal pools at
# 0x00448FA4, 0x00448FA8 and 0x00448F9C name the tables and SAVE, those of POOLS below the variant's
# fields; 0x00549138, the scene table's end, is a literal of three other sites); flips for another
# image - `entrances` and `run` check the pools and refuse an image where they differ.
ENTRANCES = 0x00543BB8
SCENES = 0x00545484
SCENES_END = 0x00549138
SCENE_SIZE = 0x8C
SAVE = 0x00587958
# The variant (item 149): Link's age and the time of day, fields of the save block read by the play
# state's init 0x004484C0 when it picks the scene's setup (REA Evidence ev_4d3441aca444ff15, its
# raw instructions; r8 = SAVE from the literal 0x004487CC minus 0x1500 at 0x00448648, r5 = SETUP_BASE
# from 0x004487D8):
# ASSUMPTION: AGE = SAVE + 4, a word, nonzero child and 0 adult: 0x004486F4-0x0044871C store the
# setup index 0 / 1 (night) when it is nonzero and 2 / 3 when it is 0; the new game's init
# 0x004499B0 stores 1 there (0x004499CC, ev_a4cd81c1045d0af4) next to entrance 187, and the 100 %
# base (an adult save) holds 0; flips if a run with AGE 1 shows an adult Link or setup 2/3.
# ASSUMPTION: the scene change overwrites AGE with the byte at P + AGE_NEXT (P the play state):
# 0x001927E0-0x001927EC, `ldrb [0x5C00 + r9]` (r9 the function's second argument), `str` to
# SAVE + 4 (ev_475a97f447741076); the game's own scene changes in 0x00491364 store 0 or 1 there just
# before they call 0x003716F0 with the play state, an entrance and 20 (0x004928FC-0x00492914,
# ev_dd7de60f743a5a4d). So the patch writes AGE_NEXT; with AGE alone the runs of round 237 read
# back AGE 0 and setup 2/3 (Kakariko, scenes 42 and 82). It leaves AGE: until the change the old
# scene still draws Link at his old age, and with AGE written too every one of 1579 runs from a new
# game's base (a child) asked for an adult ended in a data abort at pc 0x003586F4 in its first
# frame (2026-12-15); with AGE_NEXT alone they load. Flips if a run with AGE_NEXT 1 reads back AGE 0.
# ASSUMPTION: TIME = SAVE + 0xC, an unsigned halfword: the init reads it with ldrh (0x00448680) and
# sets NIGHT = SAVE + 0x10 (a word) to 0 when TIME - 0x4555 < 0x7AAC unsigned (day: 0x4555 <=
# TIME < 0xC001, 0x00448684-0x0044869C, the literal 0x004487D4) and to 1 else; the play update
# 0x002C5BA0 advances it, `ldrh [SAVE+0xC]` + a scaled speed, `strh` back (0x002C6628-0x002C6670 and
# 0x002C6754-0x002C6798, ev_ad6673ae0c7e0f84); 0x00491364 sets it to 0x8000 (0x0049295C,
# ev_dd7de60f743a5a4d), the new game to 0x6AAB (0x004499D4). The init recomputes NIGHT from TIME;
# the patch writes both so that a state read before the init agrees. Flips if a run with a night
# TIME shows setup 0/2 after the load.
# ASSUMPTION: the init sets a cutscene setup (4 + a low nibble) instead when SAVE + 0x14E4 is
# nonzero or the word at SAVE + 8 is >= 0xFFF0 (0x004486B8-0x004486EC), and replaces TIME by the
# halfword at SAVE + 0x15A4 when that is not 0xFFFF (0x0044866C-0x0044867C) and the word at SAVE + 8
# by the halfword at SAVE + 0x15A0 when that is not 0xFFEF (0x0044864C-0x00448658); `run` refuses a
# variant on a base where any of them is set. Flips if the setup read back differs with all clear.
# ASSUMPTION: a cutscene setup is reached the game's own way through NEXT_CUTSCENE (SAVE + 0x15A0, a
# halfword, 0xFFEF unset): the init copies it into SAVE + 8 (0x0044864C-0x00448658) and stores the
# setup 4 + (SAVE + 8) & 0xF (0x004486C4-0x004486EC, the literal 0xFFF0 at 0x004487DC); 0xFFFD is
# cleared to 0 first (0x0044865C-0x00448668), so cutscene 13 (setup 17) is never picked. Writing
# SAVE + 8 itself in the running scene ends in a data abort (pc 0x00371788) before the change;
# with NEXT_CUTSCENE 0xFFF0 and entrance 83 the end state reads setup 4, SAVE + 8 0xFFF0, entrance
# 83. Flips if a run with NEXT_CUTSCENE 0xFFF0 + N reads back another setup right after the load.
CUTSCENE_BASE, CUTSCENE_SKIP = 4, 0xD
AGE, TIME, NIGHT = 4, 0xC, 0x10                 # offsets in SAVE
AGE_NEXT = 0x5C00                               # an offset in the play state, a byte
SETUP_BASE = 0x00588958                         # SAVE + 0x1000
SETUP = SETUP_BASE + 0x4E8                      # the setup index the init stores (0x004486EC..)
CUTSCENE_ON = SETUP_BASE + 0x4E4                # nonzero: a cutscene setup (0x004486B8)
CUTSCENE, CUTSCENE_FIRST = 8, 0xFFF0            # SAVE + 8 >= 0xFFF0: a cutscene setup (0x004486CC)
NEXT_TIME, NEXT_CUTSCENE = 0x15A4, 0x15A0       # SAVE + ..: 0xFFFF / 0xFFEF when unset
DAY_FIRST, DAY_SPAN = 0x4555, 0x7AAC            # 0x00448688-0x00448690
AGES = {"child": 1, "adult": 0}
TIMES = {"day": 0x8000, "night": 0x0000}        # 0x8000 the game's own (0x0049295C); 0 not day
POOLS = {0x00448FA4: ENTRANCES, 0x00448FA8: SCENES, 0x00448F9C: SAVE,
         0x004487CC: SAVE + 0x1500, 0x004487D8: SETUP_BASE, 0x004487D4: DAY_SPAN,
         0x00449A0C: SAVE}
# The scene files (--cutscenes), read from code.elf with llvm-objdump (addresses, never bytes):
# ASSUMPTION: the scene table's entry holds at +0 the NUL-terminated `rom:/scene/<name>_info.zsi`
# path of the scene's file (a 0x44-byte field; the archive's path follows at +0x44), and entries
# 0..13 (0x7A8 bytes) are copied in at run time by 0x002EAFB4 from DUNGEONS (SAVE + 0xE == 0) or
# DUNGEONS_MQ (else; 0x002EAFC4-0x002EAFDC, its pools 0x002EAFE0-0x002EAFF0); flips if a scene the
# game loads has no file of that name in the RomFS (scenes 101-110 have none: see above).
# ASSUMPTION: a scene file's commands start at its offset 0x10, 8 bytes each, the code in byte 0, a
# u32 at +4; the command loop 0x002E4DE4 ends at code 0x14 (0x002E4E00) and calls the handler
# table 0x0053CC84 (its literal at 0x002E4E8C) for a code below 26. Code 0x18 (ALT_CMD, handler
# 0x00378FF8) is the alternate-header list: for a setup k != 0 it takes the u32 at list + 4 * (k-1)
# (list = 0x10 + the command's u32; every offset is from the file's 0x10) and, when nonzero, runs
# the header there instead of the rest of the main one (0x00379008-0x00379040); 0 falls back to
# the main header (setup 3: to setup 2's entry first, 0x003790C0-0x003790D0). The list holds no
# length: it ends at the first entry that is neither 0 nor an offset before the list whose
# commands reach 0x14 before it (the alternate headers lie between the main header and the list,
# the room list's paths follow it), and at setup 19 (the cutscene index's nibble). Flips if a
# scene's list runs into data that passes that test (a setup the entrance table has no group for,
# named on stderr by `run`).
DUNGEONS, DUNGEONS_MQ, DUNGEON_SIZE, MQ = 0x004DC400, 0x004DCBA8, 0x7A8, 0xE
SCENE_NAME = 0x44
ZSI_BASE, CMD_END, ALT_CMD, CMD_CODES = 0x10, 0x14, 0x18, 26
HANDLERS = 0x0053CC84
SCENE_POOLS = {0x002EAFE4: DUNGEONS, 0x002EAFE8: DUNGEONS_MQ, 0x002EAFEC: DUNGEON_SIZE,
               0x002EAFF0: SCENES, 0x002EAFE0: SAVE, 0x002E4E8C: HANDLERS,
               HANDLERS + 4 * ALT_CMD: 0x00378FF8, 0x00379170: SETUP_BASE,
               0x004487D0: 0xFFEF, 0x004487DC: CUTSCENE_FIRST}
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

    def has(self, va, n):
        return any(base <= va and va + n <= base + size for base, off, size in self.segs)

    def u32(self, va):
        return struct.unpack("<I", self.read(va, 4))[0]


def entrance_table(elf):
    """[(entrance, scene)] for every entrance (count from the table's end, SCENES - 8: the
    word pair there is no entry; ASSUMPTION: the entrances end where the next table's literal
    0x0054547C begins; flips if an entrance above 1584 is ever reached)."""
    use_region(elf, POOLS)
    n = (SCENES - 8 - ENTRANCES) // 4
    return [(i, struct.unpack("<b", elf.read(ENTRANCES + 4 * i, 1))[0]) for i in range(n)]


def entrance_spawns(elf):
    """[spawn byte] of every entrance of entrance_table, index = entrance: byte 1 of the
    4-byte entry: 0x00449104 loads it from ENTRANCES[SAVE word 0 + the setup] and 0x0044910C
    stores it to P + 0x5C02, which the spawn command 0x00256BD8 reads at 0x00256BEC (see
    group_starts)."""
    return [elf.read(ENTRANCES + 4 * e + 1, 1)[0] for e, _ in entrance_table(elf)]


def loaded_scene(table, entrance, setup):
    """The scene the game loads for the entrance number `entrance` with the setup index `setup`:
    the scene byte of ENTRANCES[entrance + setup] (site 0x00448F28: the save word 0 plus the setup
    index, then the same load as the table's other site); None past the table."""
    i = entrance + setup
    return table[i][1] if 0 <= i < len(table) else None


def first_entrances(elf, setup=0):
    """{scene: (first entrance, count)} for the scenes the scene table has, the scene of an
    entrance e being the one the game loads for it with `setup` (loaded_scene)."""
    scenes = (SCENES_END - SCENES) // SCENE_SIZE
    out = {}
    table = entrance_table(elf)
    for e, _ in table:
        s = loaded_scene(table, e, setup)
        if s is not None and 0 <= s < scenes:
            first, n = out.get(s, (e, 0))
            out[s] = (first, n + 1)
    return out


# --- the scene files' cutscene setups (--cutscenes) ----------------------------------------
def scene_files(elf, mq):
    """{scene: RomFS path} of the scene table as the game holds it after 0x002EAFB4 (entries 0..13
    from DUNGEONS, or DUNGEONS_MQ when the save's MQ byte is set); a scene without a name is left
    out."""
    use_region(elf, SCENE_POOLS)
    out = {}
    for s in range((SCENES_END - SCENES) // SCENE_SIZE):
        at = SCENES + SCENE_SIZE * s
        if s * SCENE_SIZE < DUNGEON_SIZE:
            at = (DUNGEONS_MQ if mq else DUNGEONS) + SCENE_SIZE * s
        name = elf.read(at, SCENE_NAME).split(b"\0")[0].decode("latin1")
        if name:
            out[s] = name[4:] if name.startswith("rom:") else name
    return out


def alt_headers(d):
    """[(setup k, header offset)] of the alternate headers a scene file's list (see the ASSUMPTION
    at ALT_CMD) has a nonzero entry for, in order; [] without the command."""
    def u32(o):
        return struct.unpack_from("<I", d, o)[0]

    def header_before(o, limit):   # a command stream at o that reaches CMD_END before limit
        while o + 8 <= limit:
            if d[o] == ALT_CMD:
                return False
            if d[o] == CMD_END:
                return True
            o += 8
        return False
    at, lst = ZSI_BASE, None
    while at + 8 <= len(d) and d[at] != CMD_END:
        if d[at] == ALT_CMD:
            lst = ZSI_BASE + u32(at + 4)
            break
        at += 8
    if lst is None:
        return []
    out = []
    for k in range(1, CUTSCENE_BASE + 16):
        o = lst + 4 * (k - 1)
        if o + 4 > len(d):
            break
        v = u32(o)
        if v == 0:
            continue
        if v % 4 or not header_before(ZSI_BASE + v, lst):
            break
        out.append((k, ZSI_BASE + v))
    return out


def cutscene_setups(d):
    """The cutscene setups (>= 4) a scene file's alternate-header list has a header for (see the
    ASSUMPTION at ALT_CMD), in order; [] without the command."""
    return [k for k, _ in alt_headers(d)
            if k >= CUTSCENE_BASE and k - CUTSCENE_BASE != CUTSCENE_SKIP]


EXIT_CMD = 0x13


def scene_exits(d, count):
    """The entrance numbers (< count) in the exit lists of a scene file's main and alternate
    headers. ASSUMPTION: command 0x13 is the exit list, its u32 (from the file's 0x10) the offset
    of halfwords the play update indexes 1-based (0x003366E0-0x003366EC: a load of the pointer the
    handler 0x002A9E2C stores at P + 0x5C1C, then ldrsh at 2 * (n - 1)); the list ends where the
    next offset of the same header begins (a list has no length); flips if a list read this way
    holds a value that no door, trigger or cutscene of its scene uses."""
    def u32(o):
        return struct.unpack_from("<I", d, o)[0]
    out = set()
    for h in [ZSI_BASE] + [o for _, o in alt_headers(d)]:
        cmds, at = [], h
        while at + 8 <= len(d) and d[at] != CMD_END:
            cmds.append((d[at], u32(at + 4)))
            at += 8
        offs = [v for _, v in cmds]
        for c, v in cmds:
            if c != EXIT_CMD:
                continue
            end = min([o for o in offs if o > v] + [len(d) - ZSI_BASE])
            for o in range(ZSI_BASE + v, ZSI_BASE + end - 1, 2):
                n, = struct.unpack_from("<H", d, o)
                if n < count:
                    out.add(n)
    return out


def group_starts(table, exits, spawns):
    """The entrances a group of setups starts at: every entrance that begins a run of one scene
    in the table, every entrance whose spawn byte (`spawns`, entrance_spawns) differs from the
    one before it, and every entrance a scene's exit list names (`exits`: a set).
    ASSUMPTION: the game adds the setup (site 0x00448F28) to an entrance it was given as a
    destination, and a group runs from there to the next such entrance; flips if a play-through
    reaches an entrance + setup whose entrance neither starts a run nor is in an exit list (the
    destinations the code itself names, cutscene scripts and warps, are not read here).
    ASSUMPTION: one group's setups share the spawn byte, so a change of it inside a run of one
    scene starts a group. The byte is the index the spawn command (0x00256BD8, its byte read at
    0x00256BEC from P + 0x5C02) takes into the setup's entrance list (P + 0x5C18, set by command
    6 at 0x003791B4; two bytes an entry, no length): every group-first entrance of the USA table
    keeps one byte over setups 0-3, every cutscene pair formed without this rule whose e + setup
    carries another byte indexes at or past the end of that setup's entrance list (the list read
    up to the header's next offset), and those were the rows ending in the spawn-command aborts
    (pc 0x00256C4C / 0x00256C34 / 0x00256C48 / 0x00379028), 0x0044EBA8, 0x004645A8 and err:f;
    flips if a cutscene setup the game plays is named unreached by `run`, or a play-through
    enters a scene where ENTRANCES[e + setup] holds another spawn byte than ENTRANCES[e]."""
    out = {e for e in exits if 0 <= e < len(table)}
    for e, s in table:
        if e == 0 or table[e - 1][1] != s or spawns[e] != spawns[e - 1]:
            out.add(e)
    return out


def cutscene_units(table, setups, scenes, every, starts):
    """[(entrance, setup)] for each scene of `scenes` and each of its setups (setups: {scene:
    [setup]}): the first entrance e of a group (`starts`, group_starts) whose group reaches the
    setup, i.e. ENTRANCES[e .. e + setup] all name the scene and none of e + 1 .. e + setup starts
    another group (every such e with `every`); and the (scene, setup) pairs no group reaches.
    ASSUMPTION: the game's cutscene entrances are such groups (4 setups + the scene's cutscenes,
    site 0x00448F28 adds the setup); flips if a cutscene setup the game plays is named as
    unreached here."""
    units, missing = [], []
    for s in sorted(scenes):
        for k in setups.get(s, []):
            es = [e for e in range(len(table) - k) if e in starts
                  and all(table[e + j][1] == s for j in range(k + 1))
                  and not any(e + j in starts for j in range(1, k + 1))]
            if not es:
                missing.append((s, k))
            units += [(e, k) for e in (es if every else es[:1])]
    return units, missing


def romfs_reader(rom):
    """read(path) -> the RomFS file's bytes or None (tools/material-sweep.py's RomFS walk,
    docs/rom-layout.md "RomFS")."""
    import importlib.util
    spec = importlib.util.spec_from_file_location(
        "material_sweep", os.path.join(ROOT, "tools/material-sweep.py"))
    ms = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ms)
    files, rd = ms.romfs_files(rom)
    where = {p: (o, n) for p, o, n in files}
    return lambda p: rd(*where[p]) if p in where else None


def scene_cutscenes(elf, mq, read):
    """{scene: [cutscene setup]} from the scene files read(path) returns (None: no file)."""
    out = {}
    for s, path in scene_files(elf, mq).items():
        d = read(path)
        if d is not None:
            out[s] = cutscene_setups(d)
    return out


def scene_exit_sets(elf, mq, read, count):
    """{scene: set of exit-list entrances} from the scene files read(path) returns."""
    out = {}
    for s, path in scene_files(elf, mq).items():
        d = read(path)
        if d is not None:
            out[s] = scene_exits(d, count)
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


def play_words():
    """The play state's P+4 and P+8 words in the image in use (US 0x0045238C, 0x0044E290)."""
    a, b = to_region(0x0045238C), to_region(0x0044E290)
    if a is None or b is None:
        die("the play state's words are in a band gap of " + REGION)
    return a, b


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
        for m in re.finditer(re.escape(struct.pack("<II", *play_words())), body):
            if m.start() % 4 == 0 and m.start() >= 4:
                hits.append(start + m.start() - 4)
    return hits


def load_state(d):
    with open(os.path.join(d, "guest.bin"), "rb") as f:
        return f.read()


def parse_variant(age, time):
    """(age word or None, time halfword or None) from the --age / --time option values: child |
    adult, day | night | a number 0..0xFFFF (the raw TIME); anything else is refused."""
    a = t = None
    if age is not None:
        if age not in AGES:
            die("--age %r: child or adult" % age)
        a = AGES[age]
    if time is not None:
        if time in TIMES:
            t = TIMES[time]
        else:
            try:
                t = int(time, 0)
            except ValueError:
                t = -1
            if not 0 <= t <= 0xFFFF:
                die("--time %r: day, night or a number 0..0xffff" % time)
    return a, t


def parse_cutscene(n):
    """The cutscene number of --cutscene (0..15, not 13: SAVE + 8 0xFFFD is cleared) or a refusal."""
    try:
        c = int(n, 0)
    except (TypeError, ValueError):
        c = -1
    if not 0 <= c <= 15 or c == CUTSCENE_SKIP:
        die("--cutscene %r: a number 0..15, not 13" % n)
    return c


def is_night(t):
    return int(not (t - DAY_FIRST) % 0x10000 < DAY_SPAN)   # 0x00448684-0x0044869C, unsigned


def variant_writes(play, variant, cutscene=None):
    """The (address, bytes) the variant writes: AGE_NEXT in the play state, TIME with its NIGHT in
    SAVE; a cutscene its index in NEXT_CUTSCENE."""
    a, t = variant
    out = []
    if cutscene is not None:
        out.append((SAVE + NEXT_CUTSCENE, struct.pack("<H", CUTSCENE_FIRST + cutscene)))
    if a is not None:
        out.append((play + AGE_NEXT, struct.pack("<B", a)))
    if t is not None:
        out += [(SAVE + TIME, struct.pack("<H", t)), (SAVE + NIGHT, struct.pack("<I", is_night(t)))]
    return out


def variant_setup(blob, variant, cutscene=None):
    """(age word, TIME, setup index) the init should pick for the variant (0x004486F4-0x0044871C;
    a cutscene's 4 + its number, 0x004486E0-0x004486EC), with the base state's own AGE / TIME where
    the variant names none."""
    a, t = variant
    age = a if a is not None else struct.unpack("<I", peek_blob(blob, SAVE + AGE, 4))[0]
    tm = t if t is not None else struct.unpack("<H", peek_blob(blob, SAVE + TIME, 2))[0]
    if cutscene is not None:
        return age, tm, CUTSCENE_BASE + cutscene
    return age, tm, (0 if age else 2) + is_night(tm)


def variant_label(blob, variant, cutscene=None):
    """`<age>/<time> setup <n>` (with a cutscene `<age>/<time> cutscene <c> setup <n>`): the
    variant and the setup index the init should pick for it."""
    age, tm, setup = variant_setup(blob, variant, cutscene)
    name = lambda d, v: next((k for k, x in d.items() if x == v), "0x%04x" % v)
    cs = "" if cutscene is None else " cutscene %d" % cutscene
    return "%s/%s%s setup %d" % ("child" if age else "adult", name(TIMES, tm), cs, setup)


def variant_blockers(blob):
    """What in the base state would make the init ignore AGE / TIME (see the ASSUMPTION above)."""
    u = lambda addr, n: struct.unpack("<I" if n == 4 else "<H", peek_blob(blob, addr, n))[0]
    out = []
    if u(CUTSCENE_ON, 4):
        out.append("0x%08x is set (a cutscene setup)" % CUTSCENE_ON)
    if CUTSCENE_FIRST <= u(SAVE + CUTSCENE, 4) < 0x80000000:
        out.append("SAVE+8 is 0x%x (a cutscene setup)" % u(SAVE + CUTSCENE, 4))
    if u(SAVE + NEXT_TIME, 2) != 0xFFFF:
        out.append("SAVE+0x%x is 0x%x (replaces the time)" % (NEXT_TIME, u(SAVE + NEXT_TIME, 2)))
    if u(SAVE + NEXT_CUTSCENE, 2) != 0xFFEF:
        out.append("SAVE+0x%x is 0x%x (replaces SAVE+8)" % (NEXT_CUTSCENE,
                                                           u(SAVE + NEXT_CUTSCENE, 2)))
    return out


def copy_state(src, dst):
    """dst := a copy of the state dir src. dst may not be src, lie inside it or hold it, and an
    existing dst is replaced only when it is itself a state dir (holds guest.bin): a mistyped dst
    is refused, never removed."""
    rs, rd = os.path.realpath(src), os.path.realpath(dst)
    if rd == rs or rd.startswith(rs + os.sep) or rs.startswith(rd + os.sep):
        die("the patched state %s would overwrite its source %s" % (dst, src))
    if os.path.lexists(dst):
        if not os.path.isfile(os.path.join(dst, "guest.bin")) or os.path.islink(dst):
            die("%s exists and is not a state dir: refusing to replace it" % dst)
        shutil.rmtree(dst)
    shutil.copytree(src, dst, symlinks=True)


def write_state(dst, blob):
    with open(os.path.join(dst, "guest.bin"), "wb") as f:
        f.write(blob)


# The way back out of a grotto (read from code.elf with llvm-objdump; addresses, never bytes). The
# save block holds three 28-byte return places at SAVE + 0x14F0 (the constructor 0x00413554):
# position, yaw, Link's params, entrance, room, a byte and two words. The grottos (scene 62) and
# the fairy fountain below a hole (scene 60) are the only scenes whose floor has the exit 0x7FFF,
# which goes to the entrance of place 1 (0x003366FC-0x0033671C). The game enters them only through
# a hole (actor 0x9B; its table 0x004D87DC names the first entrance of every group of both scenes),
# and the hole fills place 1 first (0x003F2200-0x003F2230, the writer 0x0036C494). An entrance the
# sweep forces skips the hole: with place 1 empty, the exit led to entrance 0 (scene 0) with Link
# at (0, 0, 0) and params 0. His init spawns no companion for start mode 0 (0x00192428), so
# Link + 0x1724 stayed null, and the actor 0x11B he stood in wrote through it: the data abort at
# pc 0x003EF278. Measured 2026-12-16 on the 88 aborted rows of `run --every --random 11` (child)
# and `12` (adult) from the village base: 88 aborts with place 1 empty, none with it filled.
RETURN_1 = SAVE + 0x150C                        # place 1 of the three
RETURN_PARAMS = 0x4FF                           # the params the hole gives (0x003F21F4)
HOLE_ENTRANCES = frozenset([*range(0x3F, 0x43), *range(0x36D, 0x371), *range(0x598, 0x5C8),
                            *range(0x5FC, 0x600)])   # the table's 15 groups of four setups
HOLE_SCENES = (60, 62)                          # the writer leaves place 1 alone there
PLAY_SCENE, PLAY_LINK, PLAY_ROOM = 0x104, 0x20AC, 0x4C30
PLAY_FLAGS = (0x222C, 0x2248)                   # the two words the writer keeps
LINK_POS, LINK_YAW = 40, 0xBE


def return_writes(blob, play, entrance, setup):
    """The write that fills return place 1 with where Link stands in blob, as a hole does, when
    ENTRANCES[entrance + setup] is a grotto's; else none."""
    if entrance + setup not in HOLE_ENTRANCES:
        return []
    if struct.unpack("<h", peek_blob(blob, play + PLAY_SCENE, 2))[0] in HOLE_SCENES:
        return []
    link, = struct.unpack("<I", peek_blob(blob, play + PLAY_LINK, 4))
    if link == 0:
        die("the base has no Link: no return place for the grotto entrance %d" % entrance)
    return [(RETURN_1, peek_blob(blob, link + LINK_POS, 12) + peek_blob(blob, link + LINK_YAW, 2)
             + struct.pack("<H", RETURN_PARAMS) + peek_blob(blob, SAVE, 2)
             + peek_blob(blob, play + PLAY_ROOM, 1) + bytes([RETURN_PARAMS & 0xFF])
             + b"".join(peek_blob(blob, play + o, 4) for o in PLAY_FLAGS))]


def patch_state(src, dst, play, entrance, variant=(None, None), cutscene=None):
    """dst := a copy of the state dir src (copy_state) whose game changes to `entrance` on its next
    frame, with the variant's AGE / TIME (parse_variant) and the cutscene's index in its save
    block, and for a grotto the place its exit leads back to (return_writes)."""
    copy_state(src, dst)
    blob = load_state(src)
    setup = variant_setup(blob, variant, cutscene)[2]
    write_state(dst, patch_blob(blob, [(play + NEXT, struct.pack("<h", entrance)),
                                       (play + TRIGGER, struct.pack("<b", TRIGGER_GO))]
                                + variant_writes(play, variant, cutscene)
                                + return_writes(blob, play, entrance, setup)))


# --- seeded random input (item 149, step 2) ----------------------------------------------------
# A run with --random <seed> is driven, from RANDOM_START frames after the base frame to its last
# frame, by an input script made from (seed, scene, entrance, setup) alone (random_script), written
# to the run's dir as input.random. The state's HID record is made that of a run started with that
# script, none of its lines held yet (with_script), since a load refuses a state saved with another
# script than its own (docs/savestate.md; runtime/hle/ipc_hid.cpp hid_state_check).
REC_HID, REC_HIDANCHOR = 12, 13     # docs/savestate.md, guest.bin's records
HID_SIZE = 136                      # sizeof(StateHid), format 4 (runtime/hle/state.h)
HID_LINES, HID_HASH = 12 * 4, 20 * 4   # StateHid: script_lines, script_next, anchors,
                                       # anchor_next; script_hash
# docs/guest-process.md section 11: the PAD bits 0-11, in that order.
BUTTONS = ("A", "B", "SELECT", "START", "RIGHT", "LEFT", "UP", "DOWN", "R", "L", "X", "Y")
CPAD_MAX = 156
RANDOM_START = 30                   # frames after the base frame: the scene change has begun
# What the script presses, weighted: (weight, buttons, frames held). B the sword, A the action
# (talk, open, climb, roll; OoT has no jump button: Link jumps off a ledge he runs at, and an A
# while running rolls), R the shield, L targets, L+B a targeted slash, a B held for a spin attack,
# X and Y the items the save has there. Never START, SELECT (the pause and item menus) or HOME:
# a run that sits in a menu reaches no event.
RANDOM_ACTIONS = ((30, ("B",), 6), (22, ("A",), 6), (8, ("R",), 40), (8, ("L",), 45),
                  (8, ("L", "B"), 6), (4, ("B",), 70), (5, ("X",), 6), (5, ("Y",), 6))


class SplitMix64:
    """splitmix64 (Steele, Lea, Flood 2014): a fixed generator, so a script depends on nothing but
    its key (not on Python's own `random`, whose sequences are not a promise across versions)."""
    def __init__(self, seed):
        self.x = seed & (2 ** 64 - 1)

    def next(self):
        self.x = (self.x + 0x9E3779B97F4A7C15) & (2 ** 64 - 1)
        z = self.x
        z = ((z ^ (z >> 30)) * 0xBF58476D1CE4E5B9) & (2 ** 64 - 1)
        z = ((z ^ (z >> 27)) * 0x94D049BB133111EB) & (2 ** 64 - 1)
        return z ^ (z >> 31)

    def below(self, n):
        return self.next() % n


def random_lines(seed, scene, entrance, setup, first, last):
    """The script's lines `<frame> <buttons>[ CPAD <x> <y>]` for frames first..last: segments of
    0.5 to 4 seconds, each with the circle pad held in one of 16 directions (run, a walk now and
    then, centred in one of five), and 0 to 3 presses (RANDOM_ACTIONS) inside it."""
    key = hashlib.sha256(b"scene-sweep random %d %d %d %d" % (seed, scene, entrance, setup)).digest()
    rng = SplitMix64(int.from_bytes(key[:8], "little"))
    n = last - first + 1
    pad, cpad = [0] * n, [(0, 0)] * n
    t = 0
    total = sum(w for w, _, _ in RANDOM_ACTIONS)
    while t < n:
        length = 15 + rng.below(106)
        if rng.below(5) == 0:
            xy = (0, 0)
        else:
            a = rng.below(16) * math.pi / 8
            m = CPAD_MAX if rng.below(5) else 80
            xy = (int(round(m * math.cos(a))), int(round(m * math.sin(a))))
        for k in range(t, min(n, t + length)):
            cpad[k] = xy
        for _ in range(rng.below(4)):
            at, pick = t + rng.below(length), rng.below(total)
            for w, names, held in RANDOM_ACTIONS:
                if pick < w:
                    break
                pick -= w
            bits = sum(1 << BUTTONS.index(b) for b in names)
            for k in range(at, min(n, at + held)):
                pad[k] |= bits
        t += length
    lines, before = [], None
    for k in range(n):
        if (pad[k], cpad[k]) == before:
            continue
        before = (pad[k], cpad[k])
        names = "+".join(b for i, b in enumerate(BUTTONS) if pad[k] >> i & 1) or "none"
        lines.append("%d %s" % (first + k, names) + (" CPAD %d %d" % cpad[k] if cpad[k] != (0, 0)
                                                     else ""))
    return lines


def random_script(seed, scene, entrance, setup, first, last):
    """The text of a --random run's input script (random_lines with a header naming its key)."""
    return ("# scene-sweep run --random %d: scene %d entrance %d setup %d, frames %d-%d "
            "(docs/guest-process.md section 11)\n" % (seed, scene, entrance, setup, first, last)
            + "".join(l + "\n" for l in random_lines(seed, scene, entrance, setup, first, last)))


def script_fields(text):
    """(frame, pad, cpad) of each line of a script without anchors, events, GYRO, GRAV or TOUCH,
    as runtime/hle/ipc_hid.cpp script_line stores them (cpad: x in the low half, y in the high,
    each a 16-bit two's complement); anything else is refused."""
    out = []
    for line in text.split("\n"):
        if line == "" or line.startswith("#"):
            continue
        m = re.fullmatch(r"([1-9]\d{0,8}) (\S+)(?: CPAD (-?\d{1,3}) (-?\d{1,3}))?", line)
        if not m or (out and int(m.group(1)) <= out[-1][0]):
            die("not a line of a --random script: %r" % line)
        pad = 0
        if m.group(2) != "none":
            for b in m.group(2).split("+"):
                if b not in BUTTONS or pad >> BUTTONS.index(b) & 1:
                    die("not a line of a --random script: %r" % line)
                pad |= 1 << BUTTONS.index(b)
        x, y = (int(m.group(3)), int(m.group(4))) if m.group(3) else (0, 0)
        if max(abs(x), abs(y)) > CPAD_MAX:
            die("not a line of a --random script: %r" % line)
        out.append((int(m.group(1)), pad, (x & 0xFFFF) | (y & 0xFFFF) << 16))
    if not out:
        die("a --random script without lines")
    return out


def script_hash(fields):
    """runtime/hle/ipc_hid.cpp script_hash() of such a script: FNV-1a 64 over the line and anchor
    counts, then per line its ten words (frame, pad, cpad, anchor 0, touch 0, 0, event 0, gyro
    0, 0, 0; no gravity, which only a line that has one adds). A runtime that hashes otherwise
    refuses the load by name (`saved with another --input-script`), the row's guest column."""
    h = 14695981039346656037
    def add(data):
        nonlocal h
        for c in data:
            h = ((h ^ c) * 1099511628211) & (2 ** 64 - 1)
    add(struct.pack("<II", len(fields), 0))
    for frame, pad, cpad in fields:
        add(struct.pack("<10I", frame, pad, cpad, 0, 0, 0, 0, 0, 0, 0))
    return h


def with_script(blob, text):
    """blob with its HID record as saved by a run of the script `text` none of whose lines was
    held yet (lines n, next 0, no anchors, its hash) and no HIDANCHOR record; the held buttons,
    circle pad and the rest stay the state's, until the script's first line."""
    fields = script_fields(text)
    out, found = bytearray(blob[:HEADER]), 0
    for t, off, n in records(blob):
        if t == REC_HIDANCHOR:
            continue
        pay = bytearray(blob[off:off + n])
        if t == REC_HID:
            if n != HID_SIZE:
                die("the HID record is %d bytes, not %d: another state format" % (n, HID_SIZE))
            struct.pack_into("<IIII", pay, HID_LINES, len(fields), 0, 0, 0)
            struct.pack_into("<Q", pay, HID_HASH, script_hash(fields))
            found += 1
        out += struct.pack("<II", t, n) + pay
    if found != 1:
        die("the state holds %d HID records, not one" % found)
    return bytes(out)


# --- the runs -------------------------------------------------------------------------------
ROM_RANGE = re.compile(r":[0-9][0-9a-fA-FxX]*:[0-9][0-9a-fA-FxX]*$")


def with_range(rom, build):
    """`rom` as <file>:<offset>:<size>: as given when it has the range, else the file's own, from
    tools/rom-range.sh (`romtool romfs-range` of BUILD's romtool). A file that is not there is
    left to the caller's own message."""
    if ROM_RANGE.search(rom) or not os.path.isfile(rom):
        return rom
    r = subprocess.run(["sh", os.path.join(ROOT, "tools/rom-range.sh"), rom], capture_output=True,
                       text=True, env=dict(os.environ, ROMTOOL=os.path.join(build, "romtool")))
    if r.returncode != 0:
        die(r.stderr.strip())
    return r.stdout.strip()


def image_path(build):
    """The game's code.elf: IMAGE (another region's, item 145), else BUILD's import/code.elf."""
    return os.environ.get("IMAGE") or os.path.join(build, "import/code.elf")


def env_paths():
    build = os.environ.get("BUILD", os.path.join(ROOT, "build"))
    rom = os.environ.get("ROM", os.path.join(
        ROOT, "Legend of Zelda, The - Ocarina of Time 3D (USA) (En,Fr,Es) (Rev 1).cci")
        + ":0x2fd800:0x1c00c3f0")
    spec = ROM_RANGE.sub("", rom)   # the file; the range is re-derived below when ROM had none
    if not os.path.isfile(spec):
        common = subprocess.run(["git", "-C", ROOT, "rev-parse", "--path-format=absolute",
                                 "--git-common-dir"], capture_output=True, text=True).stdout.strip()
        main = os.path.dirname(common) if common else ROOT
        spec = os.path.join(main, os.path.basename(spec))
        rom = spec + (ROM_RANGE.search(rom).group(0) if ROM_RANGE.search(rom) else "")
    if not os.path.isfile(spec):
        die("no ROM at " + spec + " (set ROM=<file>[:<offset>:<size>])")
    rom = with_range(rom, build)
    for f in (os.path.join(build, "guest/guest"), image_path(build), os.path.join(build, "pica-replay")):
        if not os.path.exists(f):
            die("missing " + f)
    return build, rom


def guest(build, rom, seconds, log, *opts, script=VILLAGE_INPUT):
    """One run of the real program through tools/run-guest.sh; its exit code."""
    with open(log, "wb") as out:
        return subprocess.run(["sh", os.path.join(ROOT, "tools/run-guest.sh"),
                               image_path(build), str(seconds),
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
    for d in ("base.state", "base.cap", "base.save", "spawn"):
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


# Rows whose end is the game's own, on a pair the sweep forces: (scene, setup) -> [(the start of
# the guest column it ends with, why)]. Scene 89, setups 5 and 6 (cutscenes 1 and 2), both ages
# (round 275; the main thread's PC sampled with qemu's perf map, the stack, registers and memory
# read through qemu's gdb stub at the stop, code.elf disassembly):
# - The collision init 0x001311D0 sizes the dynamic collision lists per scene; scene 89 takes the
#   branch 0x00131280-0x001312A8: 512 polygons (32 bytes each) and 512 vertices. It takes them
#   from the play state's downward allocator (play + 0xE0), the static lookup's node table
#   (colCtx + 0x48, 0x0013159C-0x001315C0) and the table at colCtx + 0x4C first, so the
#   polygon list (0x001316C0-0x001316D4) lies right below them and its entries 512 and up
#   overwrite them.
# - The setup-5 and -6 headers of the scene's room file list two actors of id 0x5A each, setups 0,
#   1 and 4 one, setup 2 none (zsi_lists); each listed one registers two collision actors
#   (179 and 171 polygons in their headers). A child run and setup 4 thus hold 2 (the word at
#   play + 0x2074 reads 340, both run on to END), setups 5 and 6 hold 4: the word reads 700, the
#   list runs 188 entries past its 512 and over the static node table.
# - Setup 6: the static list walk 0x002BB57C (from 0x002CF090) follows a node chain that is now a
#   cycle (node 0 <-> a node past the table) and never returns: the main thread spins, no frame
#   is presented, the run ends on the time limit (exit 137). Setup 5: 0x00478340 reads [3 + 12]
#   (data abort, lr 0x00358320) while the word at play + 0x2074 reads 700 and node 0 is
#   overwritten as in setup 6; that the 3 comes from the overwritten nodes is inferred, not
#   traced.
# Nothing of the port takes part: the sizes, the allocator, the actors and the list writes are the
# game's own code and data, so the same overflow happens wherever the game runs these setups.
# ASSUMPTION: real play never loads scene 89 with setup 5 or 6 (both would overflow the same
# way); flips if a play-through (or Azahar, D29) shows scene 89 under cutscene 0xFFF1 or 0xFFF2.
# Scene 99 (Lon Lon Ranch file spot20) from its group-first entrance 343: each of three cutscene
# setups ends for one age only, in the game's own code reading what only the other age provides
# (the fault's registers and memory read through qemu's gdb stub, code.elf disassembly):
# - Setup 5 (cutscene 1), adult: the player init 0x0045B994 tail-calls the horse spawn 0x004710EC
#   for an adult (SAVE + 4 == 0, 0x0045B9AC) in a horse scene with a cutscene setup (>= 4,
#   0x0045BA78); its table entry 0x00531CF4 (scene 99, cutscene 0xFFF1, mode 5) spawns actor 20,
#   whose object 26 the room's setup-5 object list does not hold (setups 2, 3, 4 and 9 do; every
#   other entry of that table names a setup whose list holds it). The object lookup 0x00363C10
#   matches ids alone and returns -1 (read at 0x00373920), the spawn returns null, and
#   0x003513F4 stores through it (address 0x128).
# - Setup 4 (cutscene 0), child: actor 219 (only in setup 4's actor list) reads Link + 0x12B8 (the
#   horse pointer the adult spawn above stores, 0x004711FC / 0x00471458) without a check; for a
#   child no horse is spawned, the word is 0, and 0x0024AF54 reads address 0x30.
# - Setup 8 (cutscene 4), adult: 0x00117E54, for entrance 343 with setup 8 (0x00117F60-0x00117F78),
#   looks for actors 330 and 318 in a category list and reads their positions without a check;
#   actor 318's init 0x00166850 kills itself (0x00374428) when SAVE + 4 == 0, so for an adult the
#   second lookup ends at null and 0x0011800C reads address 0x28.
# The setups' lists side with that: setup 4's object list holds the horse's object and shares most
# of the rest with the adult setups 2 and 3; setup 5's shares that of the child setup 0; neither 5
# nor 8 holds the horse's object. Nothing of the port takes part: the
# lists, the age gates and the lookups are the game's code and data.
# ASSUMPTION: real play loads scene 99 setup 4 only with an adult Link and setups 5 and 8 only with
# a child; flips if a play-through (or Azahar, D29) shows Lon Lon Ranch under cutscene 0xFFF0 as a
# child or under 0xFFF1 / 0xFFF4 as an adult (the horse table's entry for 0xFFF1 is the one fact
# that points the other way: with that setup's lists the spawn it asks for fails).
GAME_OWN = {
    (89, 5): [("guest: STOP data abort at pc 0x00478340",
               "the scene's 4 collision actors (700 polygons) overrun its dynamic list of 512 "
               "(0x001311D0) into the static nodes")],
    (89, 6): [("exit 137",
               "the scene's 4 collision actors (700 polygons) overrun its dynamic list of 512 "
               "(0x001311D0) into the static nodes; the list walk 0x002BB57C loops on them")],
    (99, 4): [("guest: STOP data abort at pc 0x0024af54",
               "a child in the adult cutscene: actor 219 reads Link's horse (Link + 0x12B8), "
               "which only the adult horse spawn 0x004710EC sets")],
    (99, 5): [("guest: STOP data abort at pc 0x003513f4",
               "an adult in the child cutscene: the horse spawn (table 0x00531CF4) needs object "
               "26, which setup 5's room list lacks; the null horse is stored through")],
    (99, 8): [("guest: STOP data abort at pc 0x0011800c",
               "an adult in the child cutscene: 0x00117E54 reads actor 318, whose init kills it "
               "for an adult (0x00166850)")],
}


def game_own(scene, setup, g):
    """The guest column of a row: g as it is, or `game-own (<g>): <why>` when GAME_OWN names the
    row's (scene, setup) and g begins with that entry's result."""
    m = ABORT_PC.search(g)
    pc = to_us(int(m.group(1), 16)) if m else None   # GAME_OWN's pcs are the USA's
    us = g if pc is None else g[:m.start(1)] + "0x%08x" % pc + g[m.end(1):]
    for start, why in GAME_OWN.get((scene, setup), ()):
        if us.startswith(start):
            return "game-own (%s): %s" % (g, why)
    return g


def classify(code, glog, end_bin, pcode, plog, entrance, base_entrance):
    """A run's (guest, pica, loaded) from its files; only a run that shows each success by its own
    evidence reads END / END / yes:
      guest   its first `guest: STOP`/`FAIL` line; END only for exit 4 with `guest: END after`;
              else `exit <code>` (137: the time limit, 139: a fault with no STOP line - since
              round 239 a data abort has its STOP line).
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


def one_scene(build, rom, work, play, entrance, frames, base_entrance, meta):
    """One run's row (a tuple of strings); its files under <work>/e<entrance>/ (a cutscene's under
    <work>/e<entrance>-s<setup>/), the recording removed once replayed. Any failure of the run
    itself becomes the row's guest column."""
    try:
        return run_one(build, rom, work, play, entrance, frames, base_entrance, meta)
    except BaseException as e:   # die() is SystemExit; a pool worker must still give a row
        return row_of(meta, entrance, "sweep error: %s" % (e,), "-", "-", "-")


def row_of(meta, entrance, g, p, loaded, seen):
    """A row's strings. The setup is the one the end state holds (`seen`, what the game used for
    the load, where its own rule overrides the variant's, e.g. scene 81 for a child at 0x0044873C),
    else the one the variant asks for (meta["setup"]); a cutscene's row always names the setup it
    asked for (a cutscene that ends loads another one, which `seen` shows); the scene is the scene
    byte of ENTRANCES[entrance + setup] (loaded_scene), `?` past the table; the guest column as
    game_own reads it for that scene and setup."""
    m = re.search(r"setup=(\d+)", seen)
    setup = int(m.group(1)) if m and meta.get("cutscene") is None else meta["setup"]
    scene = loaded_scene(meta["table"], entrance, setup)
    return ("?" if scene is None else "%d" % scene, "%d" % entrance, game_own(scene, setup, g), p,
            loaded, meta["label"], seen, "%d" % setup)


def run_one(build, rom, work, play, entrance, frames, base_entrance, meta):
    d = os.path.join(work, "e%04d" % entrance + ("" if meta.get("cutscene") is None
                                                  else "-s%02d" % meta["setup"]))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    state = os.path.join(d, "start.state")
    patch_state(os.path.join(work, "base.state"), state, play, entrance, meta["variant"],
                meta.get("cutscene"))
    save = tempfile.mkdtemp(prefix="save.", dir=d)
    last = int(meta["frame"]) + frames
    script = meta["input"]
    if meta.get("random") is not None:   # the run's own script, kept in its dir to replay by hand
        scene = loaded_scene(meta["table"], entrance, meta["setup"])
        script = os.path.join(d, "input.random")
        with open(script, "w") as f:
            f.write(random_script(meta["random"], -1 if scene is None else scene, entrance,
                                  meta["setup"], int(meta["frame"]) + RANDOM_START, last))
        with open(script) as f:
            blob = with_script(load_state(state), f.read())
        with open(os.path.join(state, "guest.bin"), "wb") as f:
            f.write(blob)
    pica = meta["pica"] == "ok"   # else no renderer.bin: nothing to replay a recording against
    try:
        code = guest(build, rom, 120 + frames // 10, os.path.join(d, "guest.log"),
                     "--save-dir", save, "--frames", str(last), "--state-load", state,
                     *(("--capture", os.path.join(d, "cap")) if pica else ()),
                     "--state-save-at", str(last - 1), os.path.join(d, "end.state"),
                     script=script)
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
    seen = end_seen(os.path.join(d, "end.state", "guest.bin"))
    shutil.rmtree(os.path.join(d, "end.state"), ignore_errors=True)
    return row_of(meta, entrance, g, p, loaded, seen)


def end_seen(end_bin):
    """`setup=<n> age=<AGE> time=0x<TIME>` of an end state (what the game derived and kept after
    the load), or `-` without one."""
    if not os.path.isfile(end_bin):
        return "-"
    with open(end_bin, "rb") as f:
        blob = f.read()
    return "setup=%d age=%d time=0x%04x" % (
        struct.unpack("<I", peek_blob(blob, SETUP, 4))[0],
        struct.unpack("<I", peek_blob(blob, SAVE + AGE, 4))[0],
        struct.unpack("<H", peek_blob(blob, SAVE + TIME, 2))[0])


def cmd_run(work, frames, only, jobs, every, variant=(None, None), cutscenes=None, seed=None):
    """cutscenes: None (the variant's setup), "all" (every cutscene setup each scene's file has)
    or a cutscene number (that one, in the scenes whose file has it). seed: None (the base's own
    input script, which holds nothing after the base frame) or --random's seed."""
    work = os.path.abspath(work)
    build, rom = env_paths()
    meta = read_meta(work)
    for f in ("base.state/guest.bin",) + (("renderer.bin",) if meta["pica"] == "ok" else ()):
        if not os.path.isfile(os.path.join(work, f)):
            die("no %s in %s: run `scene-sweep.py base %s` first" % (f, work, work))
    base = load_state(os.path.join(work, "base.state"))
    elf = Elf(image_path(build))
    table = entrance_table(elf)   # also tells the image's region (find_play's words move with it)
    plays = find_play(base)
    base_entrance, = struct.unpack("<I", peek_blob(base, SAVE, 4))
    if len(plays) != 1:
        die("the base state has %d play-state candidates, want 1" % len(plays))
    if (variant != (None, None) or cutscenes is not None) and variant_blockers(base):
        die("the base state would ignore --age/--time/--cutscene: "
            + "; ".join(variant_blockers(base)))
    setup = variant_setup(base, variant)[2]
    meta = dict(meta, variant=variant, label=variant_label(base, variant), setup=setup,
                table=table, random=seed)
    if cutscenes is not None:
        mq = peek_blob(base, SAVE + MQ, 1)[0]
        read = romfs_reader(rom)
        have = scene_cutscenes(elf, mq, read)
        if cutscenes != "all":
            have = {s: [k for k in ks if k == CUTSCENE_BASE + cutscenes] for s, ks in have.items()}
        if only is not None:
            for s in only:
                if s not in have:
                    die("scene %d has no scene file" % s)
        scenes = sorted(have) if only is None else sorted(set(only))
        exits = set().union(*scene_exit_sets(elf, mq, read, len(table)).values())
        pairs, missing = cutscene_units(table, have, scenes, every, group_starts(table, exits,
                                                                              entrance_spawns(elf)))
        for s, k in missing:
            print("scene-sweep: scene %d setup %d: no entrance run reaches it" % (s, k),
                  file=sys.stderr)
        print("scene-sweep: %d runs, %d (scene, cutscene setup) pairs, %d without an entrance"
              % (len(pairs), sum(len(have.get(s, [])) for s in scenes), len(missing)),
              file=sys.stderr)
        metas = {k: dict(meta, cutscene=k - CUTSCENE_BASE, setup=k,
                         label=random_label(variant_label(base, variant, k - CUTSCENE_BASE),
                                            seed))
                 for k in {k for _, k in pairs}}
        units = [(e, metas[k]) for e, k in pairs]
    else:
        meta["label"] = random_label(meta["label"], seed)
        firsts = first_entrances(elf, setup)
        scenes = sorted(firsts) if only is None else sorted(set(only))
        for s in scenes:
            if s not in firsts:
                die("scene %d has no entrance" % s)
        if every:   # every entrance of those scenes, not only the first
            units = [(e, meta) for e, _ in table if loaded_scene(table, e, setup) in scenes]
        else:
            units = [(firsts[s][0], meta) for s in scenes]
    out = os.path.join(work, "sweep.tsv")
    with open(out + ".part", "w") as part:   # each row as it comes, kept if the sweep is cut
        def unit(u):
            r = one_scene(build, rom, work, plays[0], u[0], frames, base_entrance, u[1])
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


def random_label(label, seed):
    """The row's variant with ` random <seed>` before its ` setup <n>` (report reads the setup
    from the label's end)."""
    if seed is None:
        return label
    head, setup = label.rsplit(" setup ", 1)
    return "%s random %d setup %s" % (head, seed, setup)


def strip_frame(line):
    """A STOP line without its frame number, so the same stop in two scenes groups as one."""
    return re.sub(r" frame \d+", "", line)


def cmd_report(work):
    rows = []
    with open(os.path.join(work, "sweep.tsv")) as f:
        for line in f:
            rows.append(line.rstrip("\n").split("\t"))
    groups, variants = {}, {}
    for r in rows:
        scene, entrance, g, p, loaded = r[:5]
        if len(r) >= 7:   # a row with its variant (item 149); a 5-column row is from before
            want = r[5].rsplit(" setup ", 1)[-1]
            got = re.search(r"setup=(\d+)", r[6])
            v = variants.setdefault(r[5], [0, []])
            if got and got.group(1) == want:
                v[0] += 1
            else:
                v[1].append("%s/%s(%s)" % (scene, entrance, got.group(0) if got else r[6]))
        key = ("guest", strip_frame(g)) if g != "END" else ("pica", strip_frame(p))
        mark = "" if loaded == "yes" else "(" + loaded + ")"
        cs = "@" + r[7] if len(r) >= 8 and r[7].isdigit() and int(r[7]) >= CUTSCENE_BASE else ""
        groups.setdefault(key, []).append("%s/%s%s%s" % (scene, entrance, cs, mark))
    for (side, line), where in sorted(groups.items(), key=lambda kv: (-len(kv[1]), kv[0])):
        print("%s\t%s\t%d\t%s" % (side, line, len(where), " ".join(where)))
    for label, (same, other) in sorted(variants.items()):
        print("variant\t%s\tas-expected %d\tother %d\t%s" % (label, same, len(other),
                                                             " ".join(other)))
    lost = sum(1 for r in rows if r[4] != "yes")
    stops = sum(1 for r in rows if r[2] != "END" or r[3] not in ("END", "-"))
    print("summary scenes %d loaded %d lost %d with-stop %d" % (len(rows), len(rows) - lost, lost,
                                                                  stops))


# --- every actor spawned in a test room (item 149, step 3) --------------------------------------
# The game's own spawn path, read from code.elf with REA and llvm-objdump (REA Evidence
# ev_6b9fd7f0 (the spawn routine 0x003738d0), ev_e1b03dfd (its callers), ev_d533f795 (the call site
# in the play update 0x002E2E60), ev_944b66e9 (the room load 0x00448E38 -> 0x00452220); addresses,
# never bytes):
# ASSUMPTION: the play update calls 0x00461324 at 0x002E4054 whenever the byte P + 0x5C01 is 0; it
# spawns `count` entries (the byte P + 0x5C03) from the list at the pointer P + 0x5C10 with the
# routine 0x003738d0 and zeroes the count; the room load uses the same pair and the header command 1
# handler 0x0023447C fills it; an entry is 16 bytes, s16 id, s16 x y z, s16 rot x y z, u16 params;
# flips if a run that wrote the pair reads back a count of 0 and no actor of the id in a host
# whose objects hold the id's (the row reads `gone`, never a spawn that is claimed).
# ASSUMPTION: the actor table is 0x0050CD84, 475 entries of 32 bytes, the profile pointer at +0x14
# (null for 44 ids), the profile's s16 id at +0 (0 for Link: table ids 0, 48, 109, 143, 173) and
# its s16 object id at +8; the spawn returns null when that object is not in the play state's
# object slots (the byte P + 0x3A58 counts them, the s16 id of a slot at P + 0x3A5C + 0x80 * k;
# a negative id is a slot being loaded); flips if an id whose object a host holds reads
# `gone` with no data abort in a quiet host.
# ASSUMPTION: the actor context is at P + 0x208C, 12 type lists, a count (u32) at +0xC + 8 * type
# and the head pointer at +0x10 + 8 * type, the next actor at actor + 0x130 (a walk of a real state:
# 0x12C reaches 6 of its 11 actors), the s16 id at actor + 0 and the float position at actor + 8;
# Link is the actor of profile id 0; flips if a host's list holds none.
ACTOR_TABLE, ACTOR_COUNT, ACTOR_SIZE, ACTOR_PROFILE = 0x0050CD84, 475, 32, 0x14
PROFILE_ID, PROFILE_OBJECT = 0, 8
ACTOR_CTX, ACTOR_TYPES, ACTOR_NEXT, ACTOR_POS = 0x208C, 12, 0x130, 8
SPAWN_GUARD, SPAWN_COUNT, SPAWN_LIST = 0x5C01, 0x5C03, 0x5C10   # offsets in the play state
OBJECTS, OBJECT_SLOTS, OBJECT_STRIDE, OBJECT_MAX = 0x3A58, 0x3A5C, 0x80, 0x40
SPAWN_DX = 80.0                     # the spawn's place: Link's position plus this in x
REC_RANGE = 1                       # docs/savestate.md, guest.bin's record of one memory range
BASE_HOST = -1                      # the base state as a host (no stage 1 of its own)
SPAWN_TRIES = 3                     # hosts tried for an id whose spawn never happened
# The aborts of a params-0 spawn in a host room (item 154), each the game's own read: (pc, id) ->
# its class, from code.elf with llvm-objdump (addresses only). A child spawn is 0x0036AA20: it
# calls 0x003738D0 and links parent + 0x128 = child, child + 0x124 = parent (0x0036AA6C-0x0036AA70),
# so a child the game spawns always has a parent; the ids below marked parent are in no scene's or
# room's actor list (places) and spawned only by the child sites named.
# - own:parent - the update or draw reads the parent at +0x124 unchecked: 103 (0x0016BEFC; child
#   site 0x0027CE6C), 162 (0x0020A744; 0x001A6C24), 163 (0x0024A09C; 0x003ADACC, 0x003ADB44), 186
#   (0x0031CB38; 0x001A92BC, 0x001A9534, 0x001A962C, 0x00395DF0), 226 (0x001A250C; 0x0028C418), 350
#   (0x002A3FE0; 0x0017C258), 367 (0x002928E4; 0x0020B61C), 171 (0x003AB14C; 0x001B0290,
#   0x001B04A4; hosted by the object route).
# - own:target - 446: its first action 0x001810B4 keeps the first actor of id 331 in the list at
#   P + 0x20BC at +0x1B8 (0 when there is none) and sets 0x003E7098, which reads +0x1B8 unchecked
#   (0x003E70D0); spawned only as a child by 0x00180F2C.
# - own:child - 341: the init spawns a child of id 10 (0x0020EED0) and keeps it at +0x1A8 unchecked
#   (0x0020EED8; read at 0x00179648); that spawn returns null in a room without id 10's object; the
#   game places 341 (params 0) only in rooms 1-6 of takaraya; with that object put in the base by
#   the object route the spawn ends END, present.
# - own:object - 403: the init looks up the object an s16 table (0x004D9AFA) names for its params
#   (0x0022DE7C-0x0022DE94) and uses the slot unchecked (0x0022DEC8, read at 0x00358F04); spawned by
#   0x0011D630, 0x0011D8BC, 0x0011DA20, 0x001C81EC; with that object put in the base by the object
#   route the spawn ends END.
# - own:paths - 59: with params 0, 4 or 5 the update indexes the scene's command-13 list (the
#   pointer P + 0x5C20 its handler 0x002985F0 sets, 0 in a scene without one) unchecked
#   (0x002A5AC8-0x002A5B0C); every one of the game's 20 placements with those params is in a room
#   whose scene header (same setup) has command 13; the retry with its placed params ends END.
# - own:params - placed by the game only with other params, the retry with them ends END: 105,
#   179 (a call through a null pointer), 233 (the update reads its child's params at +0x128
#   unchecked, 0x0011A3B0; the init spawns the children by params, 0x001D1158, 0x001D119C), 53
#   (placed only with 0xFFFF; object route).
# - own:setup - 369: the init reads the pointer at 0x0050BB50 unchecked (0x0018CD74, 0x0018CE18 ->
#   0x003480BC); the game places it (params 0) only in cutscene setup 7 of spot00 and spot99, and
#   the game's own load of scene 81 in that setup (`run --cutscene 3 --only 81`) ends END.
# - open:unspawned - 130: the init 0x001BF12C -> 0x00372F38 -> 0x00358EF8 reads an object slot
#   unchecked, as 403's; no scene or room list places 130 and no spawn site with a constant id
#   names it (a computed id is not ruled out), so no params or object of the game's is known.
SPAWN_VERDICTS = {
    (0x0016BF0C, 103): "own:parent", (0x0020A79C, 162): "own:parent",
    (0x0024A0A0, 163): "own:parent", (0x0031CBD8, 186): "own:parent",
    (0x001A2514, 226): "own:parent", (0x002A40C4, 350): "own:parent",
    (0x0029293C, 367): "own:parent", (0x003E70D4, 446): "own:target",
    (0x00179658, 341): "own:child", (0x00358F04, 403): "own:object",
    (0x002A5B0C, 59): "own:paths", (0x002478F8, 105): "own:params",
    (0x00000000, 179): "own:params", (0x0011A3BC, 233): "own:params",
    (0x003AB160, 171): "own:parent", (0x0024E2CC, 53): "own:params",
    (0x003480BC, 369): "own:setup", (0x00358F04, 130): "open:unspawned"}
ABORT_PC = re.compile(r"at pc (0x[0-9a-fA-F]+)")


def us_pc(text):
    """The US pc of a logged pc (hex text) of the image in use; -1 (in no table) in a band gap."""
    u = to_us(int(text, 16))
    return -1 if u is None else u


def actor_profiles(elf):
    """{table id: (profile id, object id)} of the actor table's entries that have a profile."""
    out = {}
    for i in range(ACTOR_COUNT):
        p = elf.u32(ACTOR_TABLE + ACTOR_SIZE * i + ACTOR_PROFILE)
        if p:
            out[i] = (struct.unpack("<h", elf.read(p + PROFILE_ID, 2))[0],
                      struct.unpack("<h", elf.read(p + PROFILE_OBJECT, 2))[0])
    return out


def spawnable(profiles):
    """The table ids a spawn is made for: a profile, and not Link's (profile id 0)."""
    return sorted(i for i, (pid, _) in profiles.items() if pid != 0)


def actor_list(blob, play):
    """[(type, address, id)] of every actor in the play state's lists (a list is cut at 500)."""
    u32 = lambda a: struct.unpack("<I", peek_blob(blob, a, 4))[0]
    out = []
    for t in range(ACTOR_TYPES):
        h, k = u32(play + ACTOR_CTX + 0x10 + 8 * t), 0
        while h and k < 500:
            out.append((t, h, struct.unpack("<h", peek_blob(blob, h, 2))[0]))
            h, k = u32(h + ACTOR_NEXT), k + 1
    return out


def actor_counts(blob, play):
    """{actor id: how many} over actor_list."""
    out = {}
    for _, _, i in actor_list(blob, play):
        out[i] = out.get(i, 0) + 1
    return out


def link_position(blob, play):
    """(x, y, z) of the actor of id 0, or None."""
    for _, h, i in actor_list(blob, play):
        if i == 0:
            return struct.unpack("<3f", peek_blob(blob, h + ACTOR_POS, 12))
    return None


def loaded_objects(blob, play):
    """The object ids of the play state's object slots (a negative id, a slot being loaded, by its
    absolute value: the spawn's own check is what counts, the row says `gone`)."""
    n = min(peek_blob(blob, play + OBJECTS, 1)[0], OBJECT_MAX)
    return {abs(struct.unpack("<h", peek_blob(blob, play + OBJECT_SLOTS + OBJECT_STRIDE * k, 2))[0])
            for k in range(n)}


def scratch_page(blob, play):
    """The address of the highest all-zero page (within 64 pages of the top) of the writable range
    that holds the play state: nothing there needs the bytes, a spawn entry is read once.
    ASSUMPTION: the top of the heap range is unused in a state of a few seconds; flips if a run
    that wrote its entry there shows a changed neighbour (the 100 % base's range ends at
    0x0A034000, its last page zero)."""
    for t, off, n in records(blob):
        if t == REC_RANGE:
            addr, size, writable = struct.unpack_from("<III", blob, off)
            if writable and addr <= play < addr + size:
                for k in range(1, 65):
                    page = addr + size - k * PAGE
                    if page > play and peek_blob(blob, page, PAGE) == bytes(PAGE):
                        return page
    return None


def spawn_problem(blob, play):
    """Why a state cannot take a spawn entry (the guard byte or a pending count set, no Link, no
    free page), or None."""
    if peek_blob(blob, play + SPAWN_GUARD, 1)[0]:
        return "guard set"
    if peek_blob(blob, play + SPAWN_COUNT, 1)[0]:
        return "pending"
    if link_position(blob, play) is None:
        return "no Link"
    if scratch_page(blob, play) is None:
        return "no free page"
    return None


def spawn_writes(blob, play, ident, params=0):
    """The (address, bytes) that make the game spawn actor `ident` with `params` (default 0) at
    Link's place plus SPAWN_DX in x on its next update: the entry in the scratch page, the count 1,
    the list pointer. Positions are s16."""
    x, y, z = link_position(blob, play)
    s16 = lambda v: max(-32768, min(32767, int(v)))
    scratch = scratch_page(blob, play)
    return [(scratch, struct.pack("<hhhhhhhH", ident, s16(x + SPAWN_DX), s16(y), s16(z),
                                  0, 0, 0, params)),
            (play + SPAWN_COUNT, bytes([1])), (play + SPAWN_LIST, struct.pack("<I", scratch))]


# The scene and room files' own actor and object lists (item 154), read from the RomFS at run time
# (offsets and types only):
# ASSUMPTION: header command 1 (handler 0x0023447C) is the actor list - count the command's byte 1,
# entries at 0x10 + its u32, 16 bytes each (the spawn entry above, params the u16 at +14), stored
# as the pending pair P + 0x5C03 / P + 0x5C10 the room load spawns; command 11 (handler
# 0x003A7558) is the object list - count byte 1, s16 object ids at 0x10 + its u32, each put into
# the next object slot (0x003A75B4, 0x003A76B4); both read the same way in every header the
# ALT_CMD list names (a room file `<scene>_<n>_info.zsi` has its own); flips if a scene the sweep
# loads holds an actor or object no list names.
ACTOR_CMD, OBJECT_CMD, ACTOR_ENTRY, ENTRY_PARAMS = 1, 11, 16, 14
SCENE_DIR = "/scene/"


def zsi_headers(d):
    """[(setup, offset)] of a scene or room file's headers: the main one (setup 0) at ZSI_BASE,
    then each alternate header its ALT_CMD list names (the list's end as in cutscene_setups)."""
    u32 = lambda o: struct.unpack_from("<I", d, o)[0]

    def header_before(o, limit):
        while o + 8 <= limit:
            if d[o] == ALT_CMD:
                return False
            if d[o] == CMD_END:
                return True
            o += 8
        return False
    out, at, lst = [(0, ZSI_BASE)], ZSI_BASE, None
    while at + 8 <= len(d) and d[at] != CMD_END:
        if d[at] == ALT_CMD:
            lst = ZSI_BASE + u32(at + 4)
            break
        at += 8
    for k in range(1, CUTSCENE_BASE + 16) if lst is not None else ():
        o = lst + 4 * (k - 1)
        if o + 4 > len(d):
            break
        v = u32(o)
        if v == 0:
            continue
        if v % 4 or not header_before(ZSI_BASE + v, lst):
            break
        out.append((k, ZSI_BASE + v))
    return out


def zsi_lists(d):
    """([(setup, actor id, params)], [(setup, object id)]) of every header of a file (a list
    that runs past the file is cut there)."""
    actors, objects = [], []
    for k, at in zsi_headers(d):
        while at + 8 <= len(d) and d[at] != CMD_END:
            code, n, off = d[at], d[at + 1], ZSI_BASE + struct.unpack_from("<I", d, at + 4)[0]
            if code == ACTOR_CMD:
                for j in range(n):
                    e = off + ACTOR_ENTRY * j
                    if e + ACTOR_ENTRY <= len(d):
                        actors.append((k, struct.unpack_from("<h", d, e)[0],
                                       struct.unpack_from("<H", d, e + ENTRY_PARAMS)[0]))
            elif code == OBJECT_CMD:
                for j in range(n):
                    if off + 2 * j + 2 <= len(d):
                        objects.append((k, abs(struct.unpack_from("<h", d, off + 2 * j)[0])))
            at += 8
    return actors, objects


def places(files):
    """files: [(name, bytes)] -> ({actor id: [(name, setup, params)]}, {object id: [(name,
    setup)]}) over every header of every file."""
    actors, objects = {}, {}
    for name, d in files:
        a, o = zsi_lists(d)
        for k, i, p in a:
            actors.setdefault(i, []).append((name, k, p))
        for k, i in o:
            objects.setdefault(i, []).append((name, k))
    return actors, objects


def scene_zsi(rom):
    """[(name, bytes)] of the RomFS's scene and room files (SCENE_DIR*.zsi, name without the dir
    and `_info.zsi`), the RomFS walked as romfs_reader does."""
    import importlib.util
    spec = importlib.util.spec_from_file_location(
        "material_sweep", os.path.join(ROOT, "tools/material-sweep.py"))
    ms = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(ms)
    files, rd = ms.romfs_files(rom)
    return [(p[len(SCENE_DIR):].replace("_info.zsi", "").replace(".zsi", ""), rd(o, n))
            for p, o, n in sorted(files) if p.startswith(SCENE_DIR) and p.endswith(".zsi")]


def retry_params(placed, tried=0, most=3):
    """Up to `most` params the game's own lists give an actor ([(name, setup, params)]), the most
    frequent first (ties: the smaller value), never `tried`."""
    n = {}
    for _, _, p in placed:
        if p != tried:
            n[p] = n.get(p, 0) + 1
    return sorted(n, key=lambda p: (-n[p], p))[:most]


# The object route for an id no host room holds (item 154): the state the room load's object-list
# handler leaves for a new object, written into the base, and the game loads it.
# ASSUMPTION: 0x003A76B4-0x003A7700 put a list's object into the slot at the count: the s16
# -object at slot + 0 (P + 0x3A5C + 0x80 * k; negative: not yet loaded), 0 at slot + 4 (the
# buffer, after 0x0034FC6C frees the old one) and slot + 0xC, the count P + 0x3A58 + 1; the
# game's object update loads it and makes the id positive (a run of the 100 % base with object 12
# so read back the slot loaded, buffer and size set, and actor 18 spawned present); the play state
# has 19 slots (the bound `cmp r0, #19` of 0x0022DEA0 after the slot lookup 0x00363C10); flips if
# a slot so written stays negative in a quiet host.
OBJECT_SLOT_COUNT = 19


def object_writes(blob, play, obj):
    """The (address, bytes) that put `obj` into the next object slot as the room load does, or
    None when the slots are full or it is there already."""
    n = peek_blob(blob, play + OBJECTS, 1)[0]
    if n >= OBJECT_SLOT_COUNT or obj in loaded_objects(blob, play):
        return None
    slot = play + OBJECT_SLOTS + OBJECT_STRIDE * n
    return [(slot, struct.pack("<h", -obj)), (slot + 4, bytes(4)), (slot + 0xC, bytes(4)),
            (play + OBJECTS, bytes([n + 1]))]


def object_loaded(blob, play, obj):
    """True when a slot holds `obj` with a positive id (loaded)."""
    n = min(peek_blob(blob, play + OBJECTS, 1)[0], OBJECT_MAX)
    return any(struct.unpack("<h", peek_blob(blob, play + OBJECT_SLOTS + OBJECT_STRIDE * k, 2))[0]
               == obj for k in range(n))


def spawn_present(host_counts, blob, play, profile_id):
    """`pending` when the end state still holds the count (the game never took the entry: the
    guard byte held, or a scene change ended the update), `yes` when actors of the profile's id
    outnumber the host's own, else `gone` (spawned and died, or the spawn returned null: a spawn
    that vanished cannot be told from one that never was)."""
    if peek_blob(blob, play + SPAWN_COUNT, 1)[0]:
        return "pending"
    return "yes" if actor_counts(blob, play).get(profile_id, 0) > host_counts.get(profile_id, 0) \
        else "gone"


def cover(wanted, offers, first=()):
    """The hosts, greedily: those of `first`, then each time the host whose offer holds most of the
    wanted ids not yet covered (ties: the smaller key), until none adds one. offers {host: set}."""
    left, chosen = set(wanted), []
    for h in first:
        if h in offers:
            chosen.append(h)
            left -= offers[h]
    while left:
        gain, h = max(((len(offers[k] & left), -k) for k in offers if k not in chosen),
                      default=(0, 0))
        if gain == 0:
            break
        chosen.append(-h)
        left -= offers[-h]
    return chosen


def spawn_run(build, rom, d, state, frames, script, replay_from, replay_to=None):
    """One run of the state dir `state` for `frames` frames (from the frame of its header), its
    end state saved to <d>/end.state; with replay_from (a renderer.bin) the run records and is
    replayed against it, the renderer at the last frame saved to replay_to. (guest, pica) as
    classify reads them."""
    with open(os.path.join(state, "guest.bin"), "rb") as f:
        first, = struct.unpack("<I", f.read(0x10)[0xC:0x10])
    last = first + frames
    save = tempfile.mkdtemp(prefix="save.", dir=d)
    glog, plog = os.path.join(d, "guest.log"), os.path.join(d, "pica.log")
    try:
        code = guest(build, rom, 120 + frames // 10, glog, "--save-dir", save,
                     "--frames", str(last), "--state-load", state,
                     *(("--capture", os.path.join(d, "cap")) if replay_from else ()),
                     "--state-save-at", str(last - 1), os.path.join(d, "end.state"),
                     script=script)
    finally:
        shutil.rmtree(save, ignore_errors=True)
    pcode = None
    if replay_from and os.path.isdir(os.path.join(d, "cap")):
        with open(plog, "wb") as out:
            try:
                pcode = subprocess.run(
                    [os.path.join(build, "pica-replay"), "digest", os.path.join(d, "cap"),
                     "--load", replay_from] + (["--save", str(last - 1), replay_to]
                                               if replay_to else []),
                    stdout=out, stderr=subprocess.STDOUT, timeout=1800).returncode
            except subprocess.TimeoutExpired:
                pcode = "timeout"
        shutil.rmtree(os.path.join(d, "cap"), ignore_errors=True)
    g, p, _ = classify(code, glog, None, pcode, plog, 0, 0)
    return g, p


def host_pass(build, rom, work, play, entrances, frames, meta, jobs):
    """{entrance: (scene, guest, {object ids}, problem)} for each entrance run `frames` frames from
    the base (guest only, no recording), cached in <work>/spawn/hosts.tsv (a header line names
    frames and the base frame; another one discards the cache). `problem` is spawn_problem of the
    end state, `-` when none, `-` too for a run with no end state."""
    sp = os.path.join(work, "spawn")
    os.makedirs(sp, exist_ok=True)
    path, head = os.path.join(sp, "hosts.tsv"), "# frames %d base %s\n" % (frames, meta["frame"])
    rows = {}
    if os.path.isfile(path):
        with open(path) as f:
            lines = f.readlines()
        if lines and lines[0] == head:
            for line in lines[1:]:
                e, scene, g, objs, prob = line.rstrip("\n").split("\t")
                rows[int(e)] = (scene, g, {int(o) for o in objs.split(",") if o}, prob)
    if not rows:
        with open(path, "w") as f:
            f.write(head)
    todo = [e for e in entrances if e not in rows]
    if todo:
        print("scene-sweep: host pass, %d entrances (%d cached)" % (len(todo), len(rows)),
              file=sys.stderr)

    def one(e):
        d = os.path.join(sp, "t%04d" % e)
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        try:
            patch_state(os.path.join(work, "base.state"), os.path.join(d, "start.state"), play, e)
            g, _ = spawn_run(build, rom, d, os.path.join(d, "start.state"), frames, meta["input"],
                             None)
            objs, prob = set(), "-"
            if os.path.isfile(os.path.join(d, "end.state", "guest.bin")):
                blob = load_state(os.path.join(d, "end.state"))
                objs, prob = loaded_objects(blob, play), spawn_problem(blob, play) or "-"
            scene = loaded_scene(meta["table"], e, meta["setup"])
            return e, ("?" if scene is None else str(scene), g, objs, prob)
        except BaseException as x:   # a pool worker must still give a row
            return e, ("?", "sweep error: %s" % (x,), set(), "-")
        finally:
            shutil.rmtree(d, ignore_errors=True)
    with ThreadPoolExecutor(max_workers=jobs) as pool, open(path, "a") as f:
        for e, r in pool.map(one, todo):
            rows[e] = r
            f.write("%d\t%s\t%s\t%s\t%s\n" % (e, r[0], r[1], ",".join(map(str, sorted(r[2]))),
                                              r[3]))
            f.flush()
    return {e: rows[e] for e in entrances}


def host_stage(build, rom, work, play, entrance, frames, meta, obj=None):
    """Stage 1 of a host: the base changed to `entrance`, `frames` frames, recorded and replayed
    (when the base has a renderer.bin), end state and renderer.bin kept under <work>/spawn/h<e>/.
    With `obj` (entrance ignored) the base itself with the object put into its next slot
    (object_writes), under <work>/spawn/o<obj>/, kept only when the end state holds it loaded.
    A finished one is reused. (end state dir, renderer.bin or None) when both sides end END and
    the end state can take a spawn, else (None, reason)."""
    d = os.path.join(work, "spawn", "h%04d" % entrance if obj is None else "o%04d" % obj)
    done = os.path.join(d, "stage1.tsv")
    if not os.path.isfile(done):
        shutil.rmtree(d, ignore_errors=True)
        os.makedirs(d)
        if obj is None:
            patch_state(os.path.join(work, "base.state"), os.path.join(d, "start.state"), play,
                        entrance)
        else:
            src = load_state(os.path.join(work, "base.state"))
            writes = object_writes(src, play, obj)
            if writes is None:
                die("object %d: the base's slots are full or hold it" % obj)
            copy_state(os.path.join(work, "base.state"), os.path.join(d, "start.state"))
            write_state(os.path.join(d, "start.state"), patch_blob(src, writes))
        pica = meta["pica"] == "ok"
        g, p = spawn_run(build, rom, d, os.path.join(d, "start.state"), frames, meta["input"],
                         os.path.join(work, "renderer.bin") if pica else None,
                         os.path.join(d, "renderer.bin") if pica else None)
        shutil.rmtree(os.path.join(d, "start.state"), ignore_errors=True)
        if g != "END" or p not in ("END", "-"):
            why = "stage 1: guest %s, pica %s" % (g, p)
        elif not os.path.isfile(os.path.join(d, "end.state", "guest.bin")):
            why = "stage 1: no end state"
        else:
            end = load_state(os.path.join(d, "end.state"))
            why = spawn_problem(end, play) or "ok"
            if why == "ok" and obj is not None and not object_loaded(end, play, obj):
                why = "stage 1: object %d not loaded" % obj
        with open(done, "w") as f:
            f.write("%s\n" % why)
    with open(done) as f:
        why = f.read().strip()
    if why != "ok":
        return None, why
    return os.path.join(d, "end.state"), (os.path.join(d, "renderer.bin")
                                          if meta["pica"] == "ok" else None)


def spawn_one(build, rom, work, host, play, ident, profile, frames, meta, tag, params=0):
    """One spawn (with `params`): host = (state dir, renderer.bin or None, counts); the row's
    (guest, pica, present). The run's files under <work>/spawn/<tag>/, removed once read."""
    d = os.path.join(work, "spawn", tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(d)
    state = os.path.join(d, "start.state")
    try:
        src = load_state(host[0])
        copy_state(host[0], state)
        write_state(state, patch_blob(src, spawn_writes(src, play, ident, params)))
        g, p = spawn_run(build, rom, d, state, frames, meta["input"], host[1])
        present = "-"
        if os.path.isfile(os.path.join(d, "end.state", "guest.bin")):
            present = spawn_present(host[2], load_state(os.path.join(d, "end.state")), play,
                                    profile)
        return g, p, present
    finally:
        shutil.rmtree(d, ignore_errors=True)


def cmd_spawn(work, frames, only, jobs, entrances, hframes):
    """Every spawnable actor id once in a host room; <work>/spawn.tsv, one row per id:
    id, host (entrance, `base`, or `nohost`), guest, pica, present (yes | gone | pending | -),
    object. Then spawn-report."""
    work = os.path.abspath(work)
    build, rom = env_paths()
    meta = read_meta(work)
    for f in ("base.state/guest.bin",) + (("renderer.bin",) if meta["pica"] == "ok" else ()):
        if not os.path.isfile(os.path.join(work, f)):
            die("no %s in %s: run `scene-sweep.py base %s` first" % (f, work, work))
    base = load_state(os.path.join(work, "base.state"))
    elf = Elf(image_path(build))
    table = entrance_table(elf)   # also tells the image's region (find_play's words move with it)
    plays = find_play(base)
    if len(plays) != 1:
        die("the base state has %d play-state candidates, want 1" % len(plays))
    play = plays[0]
    profiles = actor_profiles(elf)
    ids = spawnable(profiles)
    if only is not None:
        for i in only:
            if i not in ids:
                die("actor id %d has no profile or is Link's" % i)
        ids = sorted(set(only))
    setup = variant_setup(base, (None, None))[2]
    meta = dict(meta, table=table, setup=setup)
    pica = meta["pica"] == "ok"
    if spawn_problem(base, play):
        die("the base state cannot take a spawn: " + spawn_problem(base, play))
    objects = {i: abs(profiles[i][1]) for i in ids}
    known = {BASE_HOST: (os.path.join(work, "base.state"),
                         os.path.join(work, "renderer.bin") if pica else None,
                         actor_counts(base, play))}
    offers = {BASE_HOST: {i for i in ids if objects[i] in loaded_objects(base, play)}}
    # ASSUMPTION: scenes 101-110 (and past the table) are no hosts: their scene files are not in the
    # RomFS and the load aborts (round 239 above); flips if one of them loads.
    cands = sorted({e for e, _ in table if (-1 if loaded_scene(table, e, setup) is None
                                            else loaded_scene(table, e, setup)) in range(101)}
                   ) if entrances is None else entrances
    hosts = host_pass(build, rom, work, play, cands, hframes, meta, jobs)
    for e, (scene, g, objs, prob) in hosts.items():
        if g == "END" and prob == "-":
            offers[e] = {i for i in ids if objects[i] in objs}
    bad = {}
    while True:   # the cover's hosts must end END on both sides and take a spawn
        chosen = cover(ids, {h: o for h, o in offers.items() if h not in bad}, [BASE_HOST])
        todo = [h for h in chosen if h not in known]
        if not todo:
            break
        print("scene-sweep: stage 1 of %d hosts" % len(todo), file=sys.stderr)
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            for h, r in zip(todo, pool.map(lambda e: host_stage(build, rom, work, play, e,
                                                                hframes, meta), todo)):
                if r[0] is None:
                    bad[h] = r[1]
                    print("scene-sweep: host %d refused: %s" % (h, r[1]), file=sys.stderr)
                else:
                    blob = load_state(r[0])
                    known[h] = (r[0], r[1], actor_counts(blob, play))
                    offers[h] = {i for i in ids if objects[i] in loaded_objects(blob, play)}
    placed, listed = places(scene_zsi(rom))
    # the object route (object_writes) for the ids no host room holds: one host per object
    lone = sorted({objects[i] for i in ids if not any(i in offers[h] for h in chosen)})
    if lone:
        print("scene-sweep: object route, %d objects" % len(lone), file=sys.stderr)
    refused = {}
    with ThreadPoolExecutor(max_workers=jobs) as pool:
        for o, r in zip(lone, pool.map(lambda o: host_stage(build, rom, work, play, BASE_HOST,
                                                            hframes, meta, o), lone)):
            if r[0] is None:
                refused[o] = r[1]
            else:
                known["o%d" % o] = (r[0], r[1], actor_counts(load_state(r[0]), play))
    out = os.path.join(work, "spawn.tsv")

    def unit(i):
        hs = [h for h in chosen if i in offers[h]]
        lists = "objlist:%d placed:%d" % (len(set(listed.get(objects[i], []))),
                                         len(placed.get(i, [])))
        if not hs:
            if objects[i] in refused:
                return (str(i), "nohost", "-", "-", "-", str(objects[i]),
                        "nohost:%s %s" % (refused[objects[i]].replace(" ", "_"), lists))
            hs, cls = ["o%d" % objects[i]], lists
        else:
            cls = "-"
        for h in hs[:SPAWN_TRIES]:
            g, p, present = spawn_one(build, rom, work, known[h], play, i, profiles[i][0], frames,
                                      meta, "i%03d" % i)
            if present != "pending":
                break
        m = ABORT_PC.search(g)
        if m:   # the game's own params for it, from the scene and room files
            tries = []
            for v in retry_params(placed.get(i, [])):
                rg = spawn_one(build, rom, work, known[h], play, i, profiles[i][0], frames, meta,
                               "i%03d" % i, v)[0]
                rm = ABORT_PC.search(rg)
                tries.append("0x%04x=%s" % (v, rm.group(1) if rm else short_stop(rg)))
            cls = SPAWN_VERDICTS.get((us_pc(m.group(1)), i), "open") + \
                (" retry:" + ",".join(tries) if tries else "")
        return (str(i), "base" if h == BASE_HOST else str(h), g, p, present, str(objects[i]), cls)
    with open(out + ".part", "w") as part:
        def row(i):
            r = unit(i)
            part.write("\t".join(r) + "\n")
            part.flush()
            return r
        with ThreadPoolExecutor(max_workers=jobs) as pool:
            rows = list(pool.map(row, ids))
    with open(out, "w") as f:
        for r in rows:
            f.write("\t".join(r) + "\n")
    os.remove(out + ".part")
    cmd_spawn_report(work)


def short_stop(line):
    """A guest result in one word: END, or the STOP line's first words without spaces."""
    return line if line == "END" else "_".join(strip_frame(line).split()[1:4])


def cmd_spawn_report(work):
    """The summary of <work>/spawn.tsv: each distinct guest STOP / abort (a data abort by its pc)
    and pica STOP with its ids, the ids no host room holds, the counts per column."""
    rows = []
    with open(os.path.join(work, "spawn.tsv")) as f:
        for line in f:
            rows.append(line.rstrip("\n").split("\t"))
    groups, count, classes, routed = {}, {}, {}, []
    for r in rows:
        ident, host, g, p, present = r[:5]
        if host == "nohost":
            continue
        m = ABORT_PC.search(g)
        key = ("guest", strip_frame(g) if not m else "abort pc " + m.group(1)) if g != "END" \
            else ("pica", strip_frame(p)) if p not in ("END", "-") else None
        if key:
            groups.setdefault(key, []).append(ident)
            if key[0] == "guest":
                # the table's verdict as it is now (a spawn.tsv may predate it), else the row's
                classes.setdefault(key, set()).add(
                    SPAWN_VERDICTS.get((us_pc(m.group(1)), int(ident)))
                    if m and (us_pc(m.group(1)), int(ident)) in SPAWN_VERDICTS
                    else r[6].split(" ")[0] if len(r) > 6 else "-")
        if host.startswith("o"):
            routed.append(ident)
        for k, v in (("guest", "END" if g == "END" else "stop"),
                     ("pica", p if p in ("END", "-") else "stop"), ("present", present)):
            count.setdefault(k, {})
            count[k][v] = count[k].get(v, 0) + 1
    for (side, line), ids in sorted(groups.items(), key=lambda kv: (-len(kv[1]), kv[0])):
        print("%s\t%s\t%d\t%s" % (side, line, len(ids), " ".join(ids)) +
              ("\t" + " ".join(sorted(classes[(side, line)])) if side == "guest" else ""))
    print("object route\t%d\t%s" % (len(routed), " ".join(routed)))
    nohost = [r[0] for r in rows if r[1] == "nohost"]
    print("nohost\t%d\t%s" % (len(nohost), " ".join(nohost)))
    for k in ("guest", "pica", "present"):
        print("%s\t%s" % (k, " ".join("%s %d" % kv for kv in sorted(count.get(k, {}).items()))))
    print("summary ids %d hosted %d nohost %d" % (len(rows), len(rows) - len(nohost), len(nohost)))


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
    elif cmd == "find-play" and len(a) in (1, 2):
        if len(a) == 2:   # the image's region moves the play state's words
            entrance_table(Elf(a[1]))
        for p in find_play(load_state(a[0])):
            print("0x%08x" % p)
    elif cmd == "patch" and len(a) >= 4:
        opts = dict(zip(a[4::2], a[5::2]))
        if len(a) % 2 or not set(opts) <= {"--age", "--time", "--cutscene"}:
            die(USAGE)
        cs = opts.get("--cutscene")
        patch_state(a[0], a[1], int(a[2], 0), int(a[3], 0),
                    parse_variant(opts.get("--age"), opts.get("--time")),
                    None if cs is None else parse_cutscene(cs))
    elif cmd == "peek" and len(a) in (2, 3):
        print(peek_blob(load_state(a[0]), int(a[1], 0), int(a[2], 0) if len(a) == 3 else 4).hex())
    elif cmd == "run" and len(a) >= 1:
        frames, only, every, rest = 300, None, False, a[1:]
        jobs = max(1, (os.cpu_count() or 2) // 2)
        age = time = cutscenes = seed = None
        while rest:
            if rest[0] == "--age" and len(rest) > 1:
                age = rest[1]
            elif rest[0] == "--time" and len(rest) > 1:
                time = rest[1]
            elif rest[0] == "--frames" and len(rest) > 1:
                frames = int(rest[1])
            elif rest[0] == "--only" and len(rest) > 1:
                only = [int(x, 0) for x in rest[1].split(",")]
            elif rest[0] == "--jobs" and len(rest) > 1:
                jobs = int(rest[1])
                if jobs < 1:
                    die(USAGE)
            elif rest[0] == "--cutscene" and len(rest) > 1 and cutscenes is None:
                cutscenes = parse_cutscene(rest[1])
            elif rest[0] == "--cutscenes" and cutscenes is None:
                cutscenes, rest = "all", rest[1:]
                continue
            elif rest[0] == "--random" and len(rest) > 1 and seed is None:
                if not re.fullmatch(r"\d{1,9}", rest[1]):
                    die("--random takes a seed 0..999999999")
                seed = int(rest[1])
            elif rest[0] == "--every":
                every, rest = True, rest[1:]
                continue
            else:
                die(USAGE)
            rest = rest[2:]
        if seed is not None and frames <= RANDOM_START:
            die("--random needs --frames above %d (its script starts there)" % RANDOM_START)
        cmd_run(a[0], frames, only, jobs, every, parse_variant(age, time), cutscenes, seed)
    elif cmd == "report" and len(a) == 1:
        cmd_report(a[0])
    elif cmd == "spawn" and len(a) >= 1:
        frames, hframes, only, entrances, rest = 300, 300, None, None, a[1:]
        jobs = max(1, (os.cpu_count() or 2) // 2)
        while rest:
            if len(rest) < 2:
                die(USAGE)
            if rest[0] == "--frames" and rest[1].isdigit() and int(rest[1]) > 0:
                frames = int(rest[1])
            elif rest[0] == "--host-frames" and rest[1].isdigit() and int(rest[1]) > 0:
                hframes = int(rest[1])
            elif rest[0] == "--only":
                only = [int(x, 0) for x in rest[1].split(",")]
            elif rest[0] == "--entrances":
                entrances = [int(x, 0) for x in rest[1].split(",")]
            elif rest[0] == "--jobs" and rest[1].isdigit() and int(rest[1]) > 0:
                jobs = int(rest[1])
            else:
                die(USAGE)
            rest = rest[2:]
        cmd_spawn(a[0], frames, only, jobs, entrances, hframes)
    elif cmd == "spawn-report" and len(a) == 1:
        cmd_spawn_report(a[0])
    else:
        die(USAGE)


if __name__ == "__main__":
    main(sys.argv)
