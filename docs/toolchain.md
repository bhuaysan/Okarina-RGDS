# Host toolchain — what is installed, and how each one must be invoked

Facts about *this* machine, so a later session does not re-derive them. Versions
are what the tool prints; do not trim them to a major number here.

| Tool | Version | Needed by | State |
| --- | --- | --- | --- |
| `g++` | 16.2.1 (Red Hat 16.2.1-3) | `romtool`, decoder tests | present |
| `cmake` / `make` / `ninja` | distro | build | present |
| `python3` | `/usr/bin/python3` | fixtures, gates | present |
| `qemu-arm` | 10.2.2 (`qemu-user-10.2.2-1.fc44`) | P1's differential oracle | present, 2026-11-25 |
| `clang++` | — | — | **absent**; nothing may depend on it |
| Android NDK / build-tools / `sdkmanager` | — | P3 and later | **absent** (`ROADMAP.md` queue item 4) |

## The oracle: how to invoke it

```
qemu-arm -cpu arm11mpcore ./prog.arm
```

Two things are load-bearing, and both were measured rather than assumed
(`docs/reviews/010-qemu-oracle.md`):

1. **Pin `-cpu`.** The default CPU accepts instruction encodings the 3DS's ARM11
   MPCore must fault on. A hand-encoded `udiv` — ARMv7-A only, absent from
   ARMv6K — traps as an illegal instruction under `-cpu arm11mpcore` and under
   `-cpu arm1176`, and executes normally under the default and under
   `-cpu cortex-a15`. An unpinned oracle would therefore *bless* instructions the
   device cannot run, which is the failure mode a differential test exists to
   catch. `arm11mpcore` is the closest available model to the target (the 3DS
   CPU is an ARM11 MPCore, ledger A16).
2. **The binary must be executable.** `qemu-arm` on a non-executable file exits 1
   with no diagnostic at all — no message on either stream, and `-strace` prints
   nothing. `chmod +x` is the whole fix. A harness that reads a silent exit 1 as
   "the instruction behaved differently" would report a false mismatch; treat a
   silent 1 as a harness bug.

Its one caller today is `recomp/diff_test` (`build/diff_test`): for each straight-line
sequence it writes a static ELF32 ARM image to `build/diff-test/<name>.arm`, `chmod +x`es it,
runs `qemu-arm -cpu arm11mpcore FILE` and reads 64 bytes of register file back from stdout
(r0-r14, then the pc after the block). A short read is reported as a harness bug, not as a
mismatch.

What the oracle does **not** settle: it emulates a Linux ARM user process, so its
syscall surface is Linux, not the 3DS's. It is an oracle for instruction
semantics and for register/branch behaviour, not for HLE (`svc`) results.

## Related

- `docs/assumptions.md` A15 — whether this oracle is usable for the differential
  batch. Installed and demonstrated; still `open` until a batch runs against it.
- `PLAN.md` §8.3 — where the oracle sits in the test strategy.
