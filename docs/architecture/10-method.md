# Method

This chapter tells you how we know what the other chapters claim. It covers the clean room,
the oracle, the saved references and the STOP line as the source of work. It then covers the
order host then device, the tests, and the rules we learned the hard way. A fact in this port is only as good
as the way we found it, so each rule here also says why it exists.

## The clean room

The port is a clean-room reimplementation. No one who writes code for it reads emulator source
code or leaked documents. We write each handler and each renderer feature from public
documentation, from the game's own behaviour, or from a behaviour note in our own words.

### Not allowed

Nobody who writes code for the port opens, quotes, copies or paraphrases:

- 3DS recompilers and recompiled ports of 3DS games;
- the source of any 3DS emulator (Citra, Azahar, Panda3DS, Corgi3DS and their forks), also as a
  snippet or a diff quoted in an issue, a linked pull request or a commit, and those projects'
  own write-ups of their internals;
- decompilations of a 3DS Zelda game, and decompiled or recompiled code of the N64 *Ocarina of
  Time* or *Majora's Mask*;
- leaked SDK code, leaked PICA200 documents, official Nintendo assembly listings.

### Allowed

- Public documentation: 3dbrew, GBATEK, the ARM Architecture Reference Manual, vendor
  documents, public PICA200 register pages, the devkitPro documentation.
- The fragment-lighting papers that 3dbrew's "GPU/Fragment Lighting" page names.
- The user's own game data: the RomFS, the vertex shaders (`*.shbin`), the archives (`*.zar`).
- QEMU as a test oracle for CPU results.
- Ghidra on the game image `build/import/code.elf`.
- The installed, unchanged Azahar program as a black box (see [The oracle](#the-oracle)).
- Public pages about the game: The Cutting Room Floor's page on the game, the Citra and Azahar
  compatibility pages, and those projects' issue threads about the game (their text and logs,
  not quoted code).

When it is not clear whether a source is allowed, it is not allowed until the maintainer says so.
A person who sees forbidden code by accident stops, says so, and leaves the affected code to
someone else.

### Why

The repository may become public. Code written from a description of behaviour is our own work.
Code written while reading another project's source may be a copy of it, whatever the intent.
The rule also keeps us honest about facts. A handler built from a saved page can be checked
against that page. A handler built from memory of another program's code cannot.

### Game data stays out

The repository holds no game data:

- no ROM images (`.cci`, `.cia`, `.3ds`, `.app`), no extracted assets, no `*.zar`, no
  `*.shbin`, no saves, no keys;
- no file from `build/`, which holds the game image, recordings and reference frames;
- no bytes from the game in documents, commits or test output, only offsets, types, addresses
  and counts.

Test fixtures are synthetic. A golden image in the repository comes from our own UI or from a
command list we wrote.

Run both checks from the repository root.

- `sh tools/guard-repo.sh` checks tracked names in the index, current working-tree file sizes
  and ignore rules for local dump and save folders. This is the fast pre-commit check. It
  cannot see deleted history or a staged size that differs from the working copy.
- `sh tools/guard-repo.sh --history` checks the committed tree at `HEAD` and every ancestor,
  including all sides of merges. It checks each name a blob had, even after a rename or
  deletion, and reads uncompressed sizes from Git. Findings give escaped paths and blob IDs
  without printing contents. A shallow checkout fails the check. Fetch the missing history
  with `git fetch --unshallow` before retrying.

Both checks reject game and executable extensions (including `.elf` and `.apk`), signing
files and reserved top-level paths such as `build/`, `assets/`, `romfile/` and `savefiles/`.
Project assets in other directories follow the same rules as source files. Files over
1 MiB (1,048,576 bytes) fail outside `docs/`. Saved references under `docs/` are exempt
only from the size limit. The exact names and patterns are in `tools/guard-repo.py`.

Full preflight runs both checks. CI fetches full history (`fetch-depth: 0`) for pushes to
`main`, pull requests and manual runs, including Markdown-only changes. It checks the
checked-out commit (the merge result for a pull request). For a release, check out the
release commit first. Other branches and tags outside its ancestry, reflogs, dangling
objects and submodule contents are outside the check. Names and sizes cannot identify
disguised game bytes or secrets in otherwise allowed files.

## Saved references

A fact that the code relies on is saved first, then cited. The saved pages stay in the private
working repository (212 files on 2026-12-09); `docs/reference/SOURCES.md` lists the public
address of each: 3dbrew pages, Linux man pages, Android NDK pages, the APK signature
specification and others. We save them with WebFetch.

A comment at the code names the page:

```
// futex(2) (docs/reference/futex(2) - Linux man-pages 6.13.txt): FUTEX_WAIT "tests
// that the value at the futex word ... still contains the expected value val, ..."
```

A saved page has two advantages over a link. It does not change under us, and a reviewer can
check the code against the exact text that the writer read.

The order of trust, from high to low:

1. a saved page;
2. the game's own call site (the registers the game loads before a call and reads after it);
3. an observation of the oracle;
4. an assumption, marked as one.

When an observation disagrees with a page, the page wins and the disagreement is written down.

### The game as a source

The game image is a source of its own. Ghidra and objdump on `code.elf` show which registers
the game sets before a kernel call and which it reads after. That is how we confirm a register
convention that 3dbrew does not state. Static analysis is not observed execution, so such a fact
counts as read, not as run.

## The oracle

The oracle is Azahar, an existing 3DS emulator. We use it in two ways that are kept apart.

### As a black box

Anyone may run the installed, unchanged Azahar program on the maintainer's ROM, a save and an input
we choose, and look at what comes out:

- its pictures, as reference frames;
- its sound, recorded at the host's audio server;
- the game's own state through Azahar's GDB stub: registers and guest memory at breakpoints on
  the game's addresses, for example a service reply as the game reads it.

Forbidden in this mode: Azahar's source, its log output (it names its source files and
describes its HLE), its built-in debug windows (they show its internal model), and its settings
as facts. A patched or rebuilt Azahar counts as reading its source.

A fix may rest on an observation when no page covers the fact. Its comment then says so:

```
ORACLE: Azahar <version>: <what was observed, where>; flips if a page, the hardware
or the maintainer's 3DS disagrees
```

Such an observation covers the observed case only. Other inputs still stop by name.

An observation can mislead. Azahar runs the game as the only process. So an answer that depends
on other processes, such as the HOME Menu or the first client of GSP, shows Azahar's choice and
not the hardware's. One early fix rested on such an answer. It made the game take a path that 3dbrew
says official applications "normally" do not use. We dropped the fix before the merge.

### Two teams

Some facts need more than a picture. For fragment lighting, for example, a picture shows that
something differs but not the formula. So there is a second team of one:

| | The oracle role | Everyone else |
| --- | --- | --- |
| reads Azahar's source, logs, debug windows | yes | never |
| may build its own instrumented Azahar | yes, in its own tree, never in git | no |
| writes | only behaviour notes | code, tests, docs |
| reads the notes | yes | yes |

A behaviour note says what the hardware does, in our own words: formulas, value ranges,
bit layouts, orders of operations, edge cases. It marks each fact `observed`, `read` (it is
what Azahar does, and Azahar may be wrong) or `page`. It contains no code, no pseudo-code that
follows Azahar's structure, and no Azahar names, files or line numbers.

The notes stay in the private working repository. Code that rests on a note cites it:

```
// ORACLE-NOTE: docs/oracle/fragment-lighting.md §4
```

A person who has read Azahar's source writes no code in this repository afterwards. A guard
script refuses access to the oracle's tree for everyone else. It catches accidents, not intent;
the rule is what binds.

The notes so far cover the combiner's sources when a unit is off, fragment lighting, and texture
wrap with dot3.

## Reference frames

A reference frame is a picture of a known moment of the game, made with the oracle. Reference frames live in `build/reference/`, never in git. We reach the same
moment in both programs with a save, an input script and, where needed, the GDB stub.

`sh tools/route-compare.sh <route>` runs a route on the host and prints the first frame where our
picture differs from the reference. A picture is accepted only by a comparison against a
reference or by the maintainer's eye. Once accepted, our own picture of that moment becomes a
regression golden under `build/golden/`, and `tools/golden-check.sh` compares later runs with
it.

## The STOP line

The port does not guess. A request that we have not made stops the run with a line that names
it. The guest process writes it for a kernel call, a service request or a fault:

```
guest: STOP unimplemented svc 0x21 CreateAddressArbiter
```

The renderer writes it for a register or a feature it does not handle:

```
pica: STOP <register name or id> frame <n>
```

A handler never returns a made-up value, and the renderer never draws with a default value.

### Why

A wrong value has no trail. The game goes on and fails later, far from the cause. A named stop
says exactly what to build next. In the first phases the whole work queue was the next STOP
line: run, read the STOP, build that one thing, run again.

### The loop

1. Run the game on the host:
   `sh tools/run-guest.sh build/import/code.elf 60 build/guest/guest --romfs <rom>:<offset>:<size> --save-dir "$(mktemp -d)" --frames 60`.
2. A final `guest: STOP …` is the work.
3. If the run ends `guest: END`, record it with `--capture` and replay it with `pica-replay`.
   Its `pica: STOP …` is the work.
4. If nothing stops, compare our picture with the reference frame of the same moment.

"No STOP" proves only that nothing stopped. It does not prove that the picture is right. The
title screen once replayed to the end without a stop and was still mirrored.

### Finding stops nobody has reached

A run reaches only the places its input visits. Two tools look further:

- `tools/scene-sweep.py` loads every entrance of the game and runs each for a few hundred
  frames. A sweep loaded 1526 of 1581 entrances to the end with no guest STOP.
- `tools/material-sweep.py` judges every material in the RomFS against what the renderer
  handles.

Each new STOP from a sweep becomes work.

The player's build of the app is the one exception to the hard stop. There a renderer STOP
leaves out the one draw, shows a short note and lets the game go on. The developer build, the
host tools and the sweeps keep the hard stop. A guest STOP is hard in both.

## Host first, then the device

We build and test on the host first, because the host is fast and deterministic. A feature
counts only once it shows on the device.

| Stage | Where | What runs |
| --- | --- | --- |
| guest | host, under `qemu-arm` | the guest process with the real game image, through `tools/run-guest.sh` |
| renderer | host, headless on Mesa's llvmpipe (EGL, GLES 3.2) | `pica-replay` draws a frame recording into PNG files |
| app | host | the app's native code against stand-in platform libraries (`tests/app/`) |
| everything | the device | the app, the guest process and the renderer on the Mali GPU |

The host runs are deterministic. The virtual clock moves only with the game's calls, and every
input that the host supplies follows guest progress. So a frame recording replays byte for byte,
and a renderer change is tested on the host without the device.

The host cannot show everything:

- `qemu-arm` does not implement the seccomp filter, so the safety net runs only on the device.
- Timing, the GPU driver and the display are the device's.
- llvmpipe and the Mali GPU differ, so each host golden states its tolerance.

We learned the order "device early" the hard way. For the first renderer phase, all frames were
drawn on the host only. The first device frames then ran at about 5.6 fps, showed the two
screens swapped, and had a read-back cost that no host run could show. Since then, every device
run includes the app, and the thinnest end-to-end path runs on the device first.

## Tests

`tests/run.sh` runs one script per area (`tests/<area>/run.sh`): `romtool`, `guest`, `pica`,
`boundary`, `app`, `builder`, `builder-apk`, `docs`, `tools` and others. Each area ends with
`AREA <area>: PASS`. An area that fails, or exits 0 without that line, fails the gate.

`tools/preflight.sh` is the one definition of "green":

| Stage | When | Runs |
| --- | --- | --- |
| `--fast` | each commit, by the git pre-commit script | the build, the repository guard, the areas the change touches, the docs gates |
| full | before a merge or a push, and in CI | the build, every area, both repository guards, the APK, and the ROM stage when the maintainer's ROM is present |

Every gate is checked twice: by its exit code and by its verdict line. The repository once had a
CI job that passed while it tested two files that did not exist. A check that exits 0 with empty
output is its own failure.

### Tests inside the loader

The guest tests are synthetic programs in `tests/guest/`: small C programs on `guest_test.h`,
and a few in assembly for the rewriting itself. Each runs through the real loader, under
`qemu-arm` on the host and natively on the device. Each checks its own result and reports it
through `OutputDebugString`. There is one program per kernel call or group of calls, in both
directions: a good call succeeds, and a bad argument is refused.

Each handler and each rewritten instruction has a test that fails when the code is reverted. A
plain change names the revert that was tried in its commit message.

### The ROM stage

With the maintainer's ROM present, `tests/rom/` runs the real game. Its checks in `tests/rom/checks/`
pin facts that the real program shows: the container's hashes, the RomFS tree, the words that
the title patches change, a record-and-replay round trip, savestates that load to the same run.
The ROM stage prints lines and counts only, never game bytes.

### Assumptions

An assumption in code is a comment in one fixed form:

```
// ASSUMPTION: <fact>; flips if <what>
```

The "flips if" part names the evidence that would make it false. A reader can then check the
condition instead of trusting the claim.

The old assumptions ledger takes no new rows. A row that turned out false is marked
`invalidated` and kept, because a disproved belief is the most useful kind of record. Examples:

| Belief | What disproved it |
| --- | --- |
| `.code` is compiled ARM11 code | it scored 7.30 % of words with the "always" condition against 6.25 % for random data; it was compressed |
| the exheader's flags say `.code` is not compressed | the flag is one byte at `+0x0D`, read by its documented field, and it was set |
| the lower panel's touch goes to display 2 | the maintainer's look at the device |
| one raw gyroscope unit is 1/16 °/s | the game divides the coefficient out again; one unit is 1 °/s |
| save files written through need no commit | a kill between the game's writes left a torn save |

## Spikes

A spike is a short, time-limited test of one question. It has a timebox set before it starts,
and it ends with one of three verdicts: keep, kill or needs-more. A verdict is written for
someone who did not run it, and it records what the spike cost.

Some spikes that changed the project:

| Question | Verdict |
| --- | --- |
| Can the device execute the game's ARMv6K code natively? | keep: identical results to `qemu-arm -cpu arm11mpcore` on every word tested; this ended the recompiler |
| Can an installed app start a 32-bit process and share memory with it? | keep: yes, without root |
| What does the rest of boot need, with guessed replies? | keep: a throwaway run listed the rest of the phase; an estimate of 15-30 steps became 8 |
| Does a frame cross between the processes with a blocking wake-up? | keep: about 65 µs one way |
| Can the game draw every VBlank? | needs-more: yes, but it then runs at double speed; the maintainer chose 30 fps |
| Which GL use removes the driver's floor per draw? | keep: linked programs |
| Does a performance hint let the device lower its clocks? | kill: the clocks never moved |

The private working repository keeps all of them.

## Rules we learned

Our list of learned rules holds at most ten, and `tests/run.sh` enforces the limit. A new rule
means deleting or merging an old one. Each rule came from a phase that went wrong somewhere.
In plain words:

1. **Read the section of the spec that owns a field before you infer what it means.** Why: we
   measured a compressed file for a day and called it "not code". The documented flag at
   ExHeader `+0x0D` said "compressed" all along; we had read the wrong byte of the word.
2. **A result counts only on the real artifact on the device.** Not on a fixture, a wrapper,
   another build or another GPU. Why: the first device frames showed costs and a screen order
   that no host run had shown.
3. **Numbers that change with every commit do not belong in docs; numbers a command prints
   do.** Why: a stale number in a document looks true and rots quietly.
4. **A rule that no gate enforces is decoration, and a tool that exits 0 with empty output has
   failed.** Why: a CI job passed while it tested two files that did not exist.
5. **An unimplemented request stops with a line that names it, never with a guess. A run with
   no stop proves only that.** Why: the title replayed with no stop and was still mirrored.
6. **What a person sees is settled by a look against a reference, not by a log.** Why: we read
   the panel order from `dumpsys`, and the screens were swapped on the device.
7. **Before you cut a phase into steps, run a throwaway lookahead with guessed answers, and
   never merge its guesses.** Why: it turned an estimate of 15-30 steps into 8.
8. **Every input that the host gives the guest (clock, signals, buttons) follows guest progress
   only, and time moves on every call.** Why: host time in `GetSystemTick` broke byte-identical
   logs, and a clock that moved only on one call let a yield loop wait forever.
9. **A hang with no stop is a wait that nobody signals: replay the maintainer's recorded play to name
   it. A timing number counts everything the user perceives.** Why: the game once waited forever
   on an accelerometer event while the music played on, and a sound gap was blamed on the audio
   ring for two attempts while the display was refusing pictures.
10. **Before you change something to move a gate number, split the failures by where they sit.
    One gate, one window.** Why: five changes moved nothing because the late pictures sat at
    area changes, and two windows for the same idea failed three runs on 2 ms of silence each.

One more lesson sits in the history of the project rather than in the list. We first planned a
static recompiler and spent fifteen overnight work sessions on instruction decoders and a block
graph. One read of the device's kernel configuration and a 16 KiB test program then showed, in
two hours, that the device runs the game code as it is. Before building a translator for something, test whether the target runs it
unchanged.

## Sources

- `docs/guest-process.md` §9: what `qemu-arm` cannot test
- `tools/run-guest.sh`, `tools/route-compare.sh`, `tools/scene-sweep.py`, `tools/material-sweep.py`: the work sources
- `tests/rom/checks/`: facts that the real program shows, as checks
- `docs/reference/SOURCES.md`: the public addresses of the saved documentation pages
- `tests/run.sh`, `tools/preflight.sh`: the gate's two stages and verdict lines
- `runtime/shared/boundary.h`, `runtime/pica/lighting.cpp`: examples of a saved-page citation and an `ORACLE-NOTE`
