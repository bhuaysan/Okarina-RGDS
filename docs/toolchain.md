# Host toolchain — what is installed, and how each one must be invoked

Facts about *this* machine, so a later session does not re-derive them. Versions
are what the tool prints; do not trim them to a major number here.

| Tool | Version | Needed by | State |
| --- | --- | --- | --- |
| `g++` | 16.2.1 (Red Hat 16.2.1-3) | `romtool`, decoder tests | present |
| `cmake` / `make` / `ninja` | distro | build | present |
| `python3` | `/usr/bin/python3` | fixtures, gates | present |
| `qemu-arm` | 11.1.3 (`qemu-user-11.1.3-1.fc45`) | the guest on the host (`tools/run-guest.sh`); `recomp/diff_test`'s oracle | present, 2026-12-06 |
| Mesa EGL + GLES 3.2 | the system's, through pkg-config (`egl`, `glesv2`) | `pica-replay` and the renderer's tests (ROADMAP D15); the build fails by name without them | present |
| JDK | `javac` | the app's APK (`app/build.sh`) | present |
| `clang++` | — | — | **absent**; nothing may depend on it |
| Android command-line tools | 23.0 (`android` CLI 1.1.16919734) | installing SDK packages | present, 2026-11-25 |
| Android build-tools | 35.0.0 | `aapt2`, `d8`, `zipalign`, `apksigner` | present, 2026-11-25 |
| Android platform | `android-34` | `android.jar` | present, 2026-11-25 |
| Android NDK | 27.2.12479018 (r27c, Clang 18.0.3) | native code for the device | present, 2026-11-25 |

## The Android tools: where they are and how they are driven

Everything is under `/home/ben/Tools/android-sdk` (not on `PATH`). Two things differ from
what older notes and tutorials say:

1. **`sdkmanager` is a deprecated wrapper.** Packages are installed with
   `cmdline-tools/latest/bin/android --sdk=<sdk> sdk install <package>/<version>`, and the
   names use a slash, not a semicolon: `build-tools/35.0.0`, `platforms/android-34`,
   `ndk/27.2.12479018`. `android sdk list --all` prints them.
2. **A static 32-bit executable must target the device's API level.** Built with
   `armv7a-linux-androideabi26-clang -static` it aborts at start ("TLS segment is
   underaligned"); `androideabi34` works (`docs/spikes/S8-app-launch.md`).

The app's native library and its APK are built by `sh app/build.sh <out-dir>`: the NDK's
`clang++` called directly, no Gradle and no CMake toolchain file. `docs/spikes/s8-app-launch/build.sh`
was the first working example of an APK without Gradle.

## The guest process: build, run, test

| Command | What it does | Verdict line |
| --- | --- | --- |
| `sh tools/build-guest.sh [out-dir]` | builds the 32-bit guest process (`runtime/guest` + `runtime/hle`) with the NDK | `GUEST BUILD: PASS <path>` |
| `sh tests/guest/build.sh <out-dir>` | builds the synthetic ARMv6K test programs | `GUEST FIXTURES: PASS <path>` |
| `sh tools/run-guest.sh <image.elf> [seconds] [guest]` | runs the guest process on this host under `qemu-arm`, in a pid namespace, with a time limit | the guest's exit code; 137 if the limit killed it |

Three things about this that cost time once and need not again:

1. **`unshare` is not optional.** The 32-bit C library aborts when its process id is above
   65535 ("32 bit bionic libc only accepts pid <= 65535"), and a desktop is past that.
   `tools/run-guest.sh` starts the guest in a private pid namespace.
2. **`timeout` must be a child of the namespace's first process.** As that first process
   it exits 125 without running anything; outside the namespace it cannot kill the guest.
   The script has the working form.
3. **`qemu-arm` here is not the oracle and takes no `-cpu`.** The guest process itself is
   ARMv7 code from the NDK, so it runs under `qemu-arm`'s default CPU. `-cpu arm11mpcore`
   is only for programs that must be pure ARMv6K (next section, and spike S7).

A guest program that crashes through `tools/run-guest.sh` writes no core file (`ulimit -c 0`); a
bare `qemu-arm` run would leave a `qemu_*.core` file in the current directory, which is gitignored.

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

- `docs/assumptions.md` A15 — this oracle is usable for the differential batch: verified
  (`recomp/diff_test`).
- `PLAN.md` §8.3 — where the oracle sits in the test strategy.
