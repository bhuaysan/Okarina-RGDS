# Host toolchain: what a host needs, and how each tool must be invoked

Set up on Fedora 45 on 2026-12-13. Versions are what the tool prints.

```bash
sudo dnf install cmake ninja-build gcc-c++ make binutils podman qemu-user qemu-user-static-aarch64 \
  java-25-openjdk-devel libglvnd-devel mesa-libEGL-devel python3-cryptography zip tmux rsync
```

| Tool | Version | Needed by |
| --- | --- | --- |
| `g++` | 16.2.1 (Red Hat 16.2.1-3) | `romtool`, the renderer, the host tests |
| `cmake` / `ninja` | 4.3.0 / 1.13.2 | build |
| `python3` with `cryptography` | 50.0.0 | fixtures, gates, the builder's signing |
| `qemu-arm`, `qemu-aarch64` (`qemu-user`) | 11.1.3 | the guests on the host (`tools/run-guest.sh`) |
| `podman` with `qemu-user-static-aarch64` | 6.2.1 | the arm64 container of `tools/linux/build.sh` (`--image` makes it once) |
| Mesa EGL + GLES 3.2 (`libglvnd-devel`, `mesa-libEGL-devel`) | pkg-config `egl` 1.5, `glesv2` 3.2 | `pica-replay` and the renderer's tests; the build fails by name without them |
| JDK (`java-25-openjdk-devel`) | `javac` 25.0.5 | the APKs (`app/build.sh`, `builder-apk/build.sh`; both compile with `--release 11`) |
| Android build-tools | 35.0.0 | `aapt2`, `d8`, `zipalign`, `apksigner` |
| Android platform | `android-34` | `android.jar` |
| Android NDK | 27.2.12479018 (r27c) | the guest (32-bit) and the app's library |
| Android platform-tools | `adb` 1.0.41 | the RG DS |

Optional, each a named skip or one failing check without it: `strace` (three save-kill checks of
`tests/guest`), the address sanitizer's runtime `libasan`/`libubsan` (one run of `tests/pica`),
`PySide6` for python3 (the builder's window, `tests/builder`).

## The Android tools: where they are and how they are driven

Everything is under `~/Tools/android-sdk` (not on `PATH`; `adb` is
`~/Tools/android-sdk/platform-tools/adb`). Installed without root:

```bash
mkdir -p ~/Tools/android-sdk/cmdline-tools
curl -fsSLO https://dl.google.com/android/repository/commandlinetools-linux-11076708_latest.zip
unzip commandlinetools-linux-11076708_latest.zip && mv cmdline-tools ~/Tools/android-sdk/cmdline-tools/latest
~/Tools/android-sdk/cmdline-tools/latest/bin/sdkmanager --sdk_root=$HOME/Tools/android-sdk --licenses
~/Tools/android-sdk/cmdline-tools/latest/bin/sdkmanager --sdk_root=$HOME/Tools/android-sdk \
  platform-tools "build-tools;35.0.0" "platforms;android-34" "ndk;27.2.12479018"
```

**A static 32-bit executable must target the device's API level.** Built with
`armv7a-linux-androideabi26-clang -static` it aborts at start ("TLS segment is
underaligned"); `androideabi34` works.

The app's native library and its APK are built by `sh app/build.sh <out-dir>`: the NDK's
`clang++` called directly, no Gradle and no CMake toolchain file.

## The guest process: build, run, test

| Command | What it does | Verdict line |
| --- | --- | --- |
| `sh tools/build-guest.sh [out-dir]` | builds the 32-bit guest process (`runtime/guest` + `runtime/hle`) with the NDK | `GUEST BUILD: PASS <path>` |
| `sh tools/build-guest64.sh [out-dir]` | builds the 64-bit guest process, which translates the game's code (`runtime/guest64` + `runtime/guest` + `runtime/hle`) | `GUEST64 BUILD: PASS <path>` |
| `sh tests/guest/build.sh <out-dir>` | builds the synthetic ARMv6K test programs | `GUEST FIXTURES: PASS <path>` |
| `sh tools/run-guest.sh <image.elf> [seconds] [guest]` | runs the guest process on this host under `qemu-arm` (the 64-bit guest under `qemu-aarch64`), in a pid namespace, with a time limit | the guest's exit code; 137 if the limit killed it |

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

Two things are load-bearing, and both were measured rather than assumed:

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

It had one caller, the frozen recompiler's differential test (`recomp/diff_test`, in the git
history up to commit `ceead00`); nothing in the tree calls it today.

What the oracle does **not** settle: it emulates a Linux ARM user process, so its
syscall surface is Linux, not the 3DS's. It is an oracle for instruction
semantics and for register/branch behaviour, not for HLE (`svc`) results.
