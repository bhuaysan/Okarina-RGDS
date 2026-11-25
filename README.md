# OoT3D-Native

Clean-room static recompilation of **The Legend of Zelda: Ocarina of Time 3D**
(Nintendo 3DS, `CTR-P-AQEE` Rev 1) into a native Android app for the
**Anbernic RG DS** — both screens, no emulator in the shipping path.

Our own stack, written from hardware documentation only: an ARM11→C static
recompiler, a hand-written HLE layer for the 3DS OS services, and a PICA200
command-stream translator targeting GLES 3.1. No other 3DS recompilation or
decompilation project is used as a source (`AGENTS.md` §0).

---

## Status (2026-11-24)

| | |
| --- | --- |
| **Phase** | P0 tooling **done** · P0.5 payload **BLOCKED** · P1–P6 blocked behind it |
| **Blocker** | the dump's `.code` is not ARM code — `PLAN.md` §2.1, risk R10 |
| **History** | `main` only · ROM never in git history · guard green · `sh tests/run.sh` 21/21 |

The tooling works end to end on a real dump: container verification, ExeFS
extraction, an ELF32 ARM image REA/Ghidra can open, and an ELF-independent test
gate. What does *not* work is the thing that matters — the code itself, because
the payload we extract is noise (7.30 % of words carry `cond == 0xE`; see the
measurements in `PLAN.md` §2.1).

## Try it

Requires `cmake`, `ninja`, a C++20 compiler, and your own legally obtained
decrypted dump (`.cci` or `.3ds`).

```bash
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build

sh tools/preflight.sh              # local CI: build + 41 checks + guard + config drift
sh tools/install-hooks.sh          # optional: run preflight on push, guard+tests on commit

ROM="Legend of Zelda, …(Rev 1).cci"
./build/romtool verif   "$ROM"                       # container + hash verification
./build/romtool list    "$ROM"                       # partitions, ExeFS, RomFS inventory
./build/romtool extract "$ROM" --out build/import    # .code/.banner/.icon/.logo + manifest
./build/romtool elf     "$ROM" --out build/import    # build/import/code.elf for Ghidra/REA
./build/romtool payload "$ROM" --scan                # is .code ARM code at all? (R10)
./build/romtool tree    "$ROM"                       # RomFS FST walk + its acceptance checks
./build/romtool get     "$ROM" CmbVShader.shbin --out build/import/CmbVShader.shbin
./build/romtool cfg     "$ROM" --out build/import    # basic blocks + the unresolved jumps
```

Everything ROM-derived lands in `build/` and stays out of git by design.

### Checking your work

`tools/preflight.sh` is the single definition of "green": it builds `romtool`,
runs `tests/run.sh` (41 checks, synthetic fixtures only — **no ROM needed**),
`tools/guard-repo.sh`, and the REA config drift check. It asserts each gate's
verdict line as well as its exit code, because a check that exits 0 without
printing anything is its own failure class. `.github/workflows/ci.yml` calls the
same script (`ci/gate`), so CI is a backstop rather than a second, weaker copy —
and on a private repo, whose Actions minutes are metered, the local run is the
one that matters.

## Where to read next

| File | What it gives you |
| --- | --- |
| **`ROADMAP.md`** | the live queue, phase gates, decisions already taken — **start here** |
| `PLAN.md` | design: architecture, dual-screen mapping, RG-DS performance plan, risk register |
| `AGENTS.md` | binding rules for humans and agents (clean-room, legal, code, device) |
| `docs/device-rgds.md` | measured hardware facts: RK3568, Mali-G52, **two independent 640×480 displays** |
| `docs/rom-layout.md` | verified `.cci` offsets, ExeFS/RomFS/FST structure |
| `docs/rea-setup.md` | the REA analysis backend, and what it needs to be useful |
| `docs/assumptions.md` | what we know, how it was checked, what would unmake it |
| `docs/reviews/` | how a round of work is closed and falsified |
| `docs/learnings.md` | ≤10 rules distilled from past milestones, injected every session |
| `docs/retros/` | one 20-line retro per closed phase — why the rules exist |
| `docs/spikes/` | timeboxed questions awaiting a keep/kill verdict |
| `docs/perf.md` | the measurement log — one row per run, no claim without one |
| `docs/hle-services.md` | per-service implementation status |

## Handover

There is no `START.md` to go stale. State is *derived*: `.vibe/hooks.toml` runs
`tools/session-context.py` at session start and injects the current commit,
phase, blocker and top of the queue as context. `AGENTS.md` carries the rules
(loaded automatically), `ROADMAP.md` the queue. Run
`python3 tools/session-context.py` to see exactly what a new session sees.

## Target hardware

Anbernic RG DS (`rk3568_u`, Android 14): RK3568 4×Cortex-A55, Mali-G52 2EE,
GLES 3.2, 2.9 GiB RAM, and two 640×480@60 Hz panels exposed as separate Android
displays. Top screen 400×240 → 1.6× (640×384); bottom screen 320×240 → 2.0×
(640×480, fullscreen, and it is the touch surface).

## Legal

This repository ships **tooling only**. It contains no ROM, no extracted assets,
and no recompiled or decompiled game code — those are derivative works and stay
outside version control. You must supply your own copy of the game; the APK
refuses to start without it. Not affiliated with or endorsed by Nintendo.
