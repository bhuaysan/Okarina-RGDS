# The RG DS

This chapter describes the device: the Anbernic RG DS, a clamshell Android handheld with two
screens. It gives the measured facts that the port depends on, and it explains which of them make
native execution possible. Some facts are properties of this firmware, not of the hardware. The
chapter says which, because a firmware update could change them.

The device is the first dual-screen Anbernic clamshell. It is not the RG DS Plus and not the
RG DSXX. All values below were read from the maintainer's unit over `adb`, unless a row says otherwise.

## Identity

| Property | Value |
| --- | --- |
| `ro.product.model` | `RG DS` |
| `ro.product.device` | `rk3568_u` |
| `ro.board.platform` | `rk356x` |
| `ro.hardware` | `rk30board` |
| Android | 14, SDK 34 |
| `ro.product.cpu.abi` | `arm64-v8a` |
| Kernel | 6.1.141 |
| Build type | `userdebug` |
| Fingerprint (2026-12-09) | `Anbernic/rk3568_u/rk3568_u:14/UQ1A.240205.004.B1/eng.builde.20260518.174052:userdebug/release-keys` |
| Storage | 32 GB internal, and a TF card slot |

## Compute

| Part | Value |
| --- | --- |
| System chip | Rockchip RK3568 |
| CPU | 4x Cortex-A55, up to 2.0 GHz (`nproc` = 4) |
| GPU | ARM Mali-G52 2EE (`ro.hardware.egl = mali`) |
| Graphics API | OpenGL ES 3.2 (`ro.opengles.version = 196610`). `ro.hwui.use_vulkan = true`. |
| RAM | 3 027 716 kB total (2 952 MiB), about 1.9 GiB free when idle |
| Java heap limit | `dalvik.vm.heapsize = 512m` |

All four cores are Cortex-A55. There is no big core to move a heavy thread to. Single-thread speed
is therefore the limit for the guest process and for the render thread.

The renderer uses GLES, not Vulkan. The board's Mali Vulkan driver is version 1.1 and less tested.
GLES is the path that Android's own UI renderer uses on this device.

### Clocks

The CPU has one frequency policy for all four cores, and the GPU has its own.

| Unit | Frequency steps | Governor | Measured |
| --- | --- | --- | --- |
| CPU (policy 0, cores 0–3) | 408, 600, 816, 1104, 1416, 1608, 1800, 1992 MHz | `performance` | 1992 MHz at rest and under the game |
| GPU (devfreq `fde60000.gpu`) | 200, 300, 400, 600, 700, 800 MHz | `performance` | 800 MHz |

The clocks do not step down while the game runs. A run on 2026-12-08 sampled them about once per
1.2 s: every sample was 1992 MHz and 800 MHz. A test on 2026-12-09 gave Android a performance
hint for the render thread. No clock moved, so a hint cannot make the port faster here.

## The two panels

The device has two real Android displays, not one tall display. Both are 640x480 at
60.000004 Hz.

| Android display | Name | Type | Density | Touch controller | Physical panel |
| --- | --- | --- | --- | --- | --- |
| 0 | "Built-in Screen", `local:0` | INTERNAL | 160 | `gt9xx-0` | lower panel |
| 2 | "HDMI Screen", `local:1` | EXTERNAL, `FLAG_PRESENTATION` | 213 | `gt9xx-1` | upper panel |

The port puts the 3DS top screen on the upper panel and the bottom screen on the lower panel:

1. The app finds the presentation display once at its start, with
   `DisplayManager.getDisplays(DISPLAY_CATEGORY_PRESENTATION)`. There is exactly one: display 2.
2. It shows a `Presentation` on display 2 for the top screen. `Main.java`'s `topOnPresentation()`
   decides this by the panels' shapes: the top screen goes to the activity's display only when that
   panel is the longer one, as on the RG DDS. The two panels of the RG DS are equal.
3. It uses the activity's own window on display 0 for the bottom screen.
4. It maps a touch on the lower panel from 640x480 to the 320x240 bottom screen.

Without a presentation display, the app logs `FAIL no presentation display` and stops. There is
no layout for a single display.

### Display numbers are not the same everywhere

Three tools use three numbering schemes. This cost time more than once.

| Tool | Upper panel | Lower panel |
| --- | --- | --- |
| Android (`DisplayManager`, `dumpsys display`, `input -d`) | display 2 | display 0 |
| SurfaceFlinger (`screencap -d`) | 1 | 0 |
| `dumpsys input` touch viewport | `local:1`, port 1 | `local:0`, port 0 |

`screencap -d 2` fails with an empty file. To capture the upper panel, use `screencap -d 1`.

### Which panel is which: settled by a look

The display table does not say which physical panel is which. We first read the order from
`dumpsys` output and took display 0 for the upper panel. The first device build therefore put the
3DS top screen on display 0.

On 2026-11-26 the maintainer looked at the device. Display 0 is the lower panel and display 2 the upper
one. We swapped the screens, and the maintainer confirmed the order. A finger on the lower panel reaches
the activity on display 0.

We keep a rule from this. What a person sees, such as which panel or which way up, is settled by a
look against a reference. A log does not settle it.

### Touch on display 2

An earlier spike checked display 2 with an unprivileged app (2026-11-26). Display 2 took an EGL
window surface of 640x480, and the Mali driver drew to it (`GL_RENDERER=Mali-G52`,
`GL_VERSION=OpenGL ES 3.2`). Injected touches arrived in display 2's own 640x480 coordinates, with
no offset: the presentation has no status bar or navigation bar.

On display 0 the app window does not have the full height. `Display.getHeight` gives 432 because
the navigation bar takes space, and the status bar takes 72 pixels at the top.

**Trap.** When the device dozes, both displays are off. The app still logs a shown presentation and
completed swaps, but every screenshot is black. Wake the device first
(`input keyevent KEYCODE_WAKEUP`, `wm dismiss-keyguard`). A black screenshot alone does not prove a
rendering fault.

## The Android system: 64-bit only

The Android user space of the device is 64-bit only:

| Property | Value |
| --- | --- |
| `ro.product.cpu.abilist` | `arm64-v8a` |
| `ro.product.cpu.abilist32` | empty |
| Zygote | `zygote64` only |
| `/system/lib` | absent: there are no 32-bit system libraries |

So no 32-bit Android app can run, and no 32-bit program can load an Android library. That
includes the GPU driver.

### The kernel still runs 32-bit programs

The kernel is built with `CONFIG_COMPAT=y` and `CONFIG_ARMV8_DEPRECATED=y`. With `CONFIG_COMPAT`, it
starts 32-bit ARM programs and runs them in AArch32 mode. Such a program must be static: it cannot
use a dynamic loader or libraries from the system, because there are none.

The guest process is such a program. It is a static 32-bit ARM program, built with the NDK for
API level 34. A build for API level 26 aborts at start with "TLS segment is underaligned".

### Deprecated-instruction emulation

ARMv8 removed or changed some ARMv6 and ARMv7 instructions. With `CONFIG_ARMV8_DEPRECATED`, the
kernel can emulate them. The device has three switches on:

| Switch | Instruction | State |
| --- | --- | --- |
| `abi.swp` | `SWP`, `SWPB` | 1 (emulated) |
| `abi.cp15_barrier` | CP15 barrier instructions | 1 (emulated) |
| `abi.setend` | `SETEND` | 1 (emulated) |

The game uses CP15 barriers at 61 sites. They work through this emulation, but each one costs a
kernel trap, measured at about 359 ns. So the loader replaces them with the native `DSB` and `DMB`
instructions. The game has no `SWP`.

### What the CPU gives a 32-bit program

A spike on 2026-11-25 ran one hand-written ARMv6K program on the device and under
`qemu-arm -cpu arm11mpcore` on the host. It compared 32 result words:

| Question | Result |
| --- | --- |
| Same results as the ARM11 reference? | Yes, on every word: VFPv2 single and double arithmetic, flush-to-zero and default-NaN, conversions, compare flags, `SWP`, `LDREX`/`STREX`, the ARMv6 media instructions, long multiply, unaligned loads, the carry chain, ARM and Thumb interworking. |
| Do all 3DS regions map at their own addresses? | Yes: the program at `0x00100000`, heap, stack, linear heap, VRAM, the shared pages and the thread-local page. |
| Does the thread-register read work? | Yes. `mrc p15, 0, rX, c13, c0, 3` returns the value that `set_tls` stored. |
| VFPv2 short-vector mode (`FPSCR.LEN`)? | No. ARMv8 dropped it, and the field reads back zero. The game does not use it. |

The three device runs were identical except for the timings. This result is the base of the whole
design. [Native execution](04-native-execution.md) uses it.

### The `svc` hazard

On this kernel, a 32-bit `svc N` ignores `N`. It runs the Linux system call whose number is in
`r7`. It does not fault. It does something arbitrary.

So a 3DS kernel call must never reach the Linux kernel. The spike measured two ways to catch one:

| Way | Cost per call | Use in the port |
| --- | --- | --- |
| Rewrite the `svc` word into a branch to a stub | about 6 ns | The normal path, for all 326 sites |
| A seccomp filter turns each `svc` from the game's address range into `SIGSYS`; a handler answers it | about 6 µs | The safety net, for a site that the loader missed |
| A Linux system call from our own code, with the filter active | about 360 ns | (cost of the filter for our calls) |

These are micro-measurements: three runs at 1.99 GHz and 31 °C. They are not rows of
the measurement log.

### Process numbers

The 32-bit C library refuses process ids above 65 535. The device's limit is 32 768, so this holds
here. A desktop Linux hands out larger ids, so the host runs the guest process under `qemu-arm` in
a private pid namespace (`tools/run-guest.sh`).

## Why two processes

The GPU driver of the device ships only as 64-bit libraries. A 32-bit process cannot load them, and
a 64-bit process cannot execute 32-bit code. This forces two processes:

- The **guest process** (32-bit) runs the game code and our HLE of the 3DS kernel and services.
- The **app process** (64-bit) draws with GLES, plays the sound and reads the input.

A second spike, on 2026-11-25, proved that an installed app can start the 32-bit process:

| Question | Result |
| --- | --- |
| Does the installer extract a 32-bit program from the APK? | Yes, from `lib/arm64-v8a/` under a `lib*.so` name. That is the only ABI directory that this installer extracts. |
| May an unprivileged app start it? | Yes: uid 10117, SELinux context `untrusted_app`, no root. |
| Does the spike's ARMv6K test still pass in that process? | Yes, all of it, the seccomp trap included. |
| Can the two processes share memory? | Yes: a file in the app's private storage, mapped `MAP_SHARED` by both. 2000 of 2000 exchanges were correct. |

The same spike measured about 0.33 ms per round trip with naive polling. A later spike replaced
polling with a futex in the shared file. It measured about 65 µs one way at 30 fps, with the
waiting side at 0.1 % CPU (2026-11-26). That is fast enough to hand over one frame record per frame. It is far too
slow for a kernel call. So every kernel call is answered inside the guest process.

## Security: SELinux and seccomp

The firmware that Anbernic ships is a `userdebug` build. SELinux is permissive, and `adb shell`
runs as root. App processes carry no seccomp filter (`Seccomp: 0`, also for `zygote64`). Stock
Android installs one.

These facts mattered, because every early test ran on a permissive system. A spike on 2026-12-09
switched SELinux to enforcing with `setenforce 1` and ran two paths:

| Path | Result under enforcing |
| --- | --- |
| The development app starts the guest process | It ran 1500 frames, then 3000 frames, with the title on both panels. The guest process printed `guest: net seccomp=on`. No STOP line. |
| The builder APK reads the dump, builds a game APK and installs it | The install worked. The built game started from the launcher with picture and sound. |

Over five enforcing windows, the kernel log showed one denial per window, always the same one. The
Mali driver's render thread read a sysfs file of its kernel module. The driver falls back, and every
run worked. No denial came from the guest process, its seccomp filter, the shared file, the futex,
the sound or the package installer.

So native execution does not depend on a permissive SELinux, for this firmware's policy. The test
did not cover a different policy in a future firmware, enforcing from boot, or an app seccomp
filter. A firmware update that adds one of these is the main risk to the design.
[Limits and risks](11-limits-and-risks.md) lists it.

## Temperature and power

### Thermal zones

| Zone | Trip points | Cooling devices |
| --- | --- | --- |
| `soc-thermal` (zone 0), governor `power_allocator` | 75.0 °C passive, 85.0 °C passive, 115.0 °C critical | CPU frequency and GPU frequency, bound on the 85 °C trip |
| `gpu-thermal` (zone 1) | 115.0 °C critical only | none |
| `battery` (zone 2) | none | none |

The first trip that can act is the passive trip at 75 °C. We read a run as "throttled" when any of
these is true:

- the CPU policy's `scaling_max_freq` is below 1992000,
- the GPU's `max_freq` is below 800000000,
- cooling device 0 or 2 has a `cur_state` above 0,
- the Android Thermal Status is above 0.

### Measured temperatures

| Date | Run | Peak | Throttled |
| --- | --- | --- | --- |
| not dated in the source | the title, 25 minutes, ship layout | 66.3 °C GPU, 67.5 °C system chip | no |
| 2026-12-02 | the 20-minute run of the P5 gate | 63.9 °C | no |
| 2026-12-08 | a replay of the Ganondorf fight, 3 runs | 67.5–68.1 °C GPU | no |

The game runs about 8 °C under the first trip. No run has throttled so far. So we no longer make a
throttle run for each change; the 20-minute run is made once at the ship gate.

### Power

The device draws more power under the game than a PC's USB port gives. On 2026-12-08, on PC USB
at 97 % charge, the battery current was a mean of -768 mA (3160 mW) during a scene run. Long
measurement runs use a wall charger, with `adb` over WLAN.

## Other hardware the port uses

| Part | Facts | Use |
| --- | --- | --- |
| Gyroscope | Rockchip `gyro`, fixed 200 Hz, about 148 Hz observed. The driver does not remove a bias of about 0.01 rad/s. | Aiming by motion (`hid:USER`) |
| Accelerometer | `Accel Sensor`, up to 100 Hz | Gravity for `hid:USER` |
| Sensor position | In the lower half. Its axes are the lower panel's natural Android frame. | The angle of the lid does not change gravity. |
| Lid | A Hall switch exists | Planned for the 3DS sleep event (`APT:U`) |
| Gamepad | Android `InputDevice` | Buttons and circle pad |

The maintainer tested the axes on 2026-12-04, with the device held like a 3DS. Yaw is the integral of
the z rate, pitch of the x rate, and roll of the y rate.

## The RG DDS

The port also supports the Anbernic RG DDS. It takes the same APK. Read from the maintainer's unit
over `adb` on 2026-12-19:

| Property | RG DDS | RG DS |
| --- | --- | --- |
| `ro.product.model` | `RG DDS` | `RG DS` |
| System chip | Qualcomm SG6275P (`pineapple`) | Rockchip RK3568 |
| CPU | 8 cores: 3 up to 1.90 GHz, 4 up to 2.61 GHz, 1 up to 2.80 GHz | 4 cores up to 2.0 GHz |
| 32-bit programs | none: `execve` fails with `ENOEXEC` | the kernel runs them |
| GPU | Adreno (`GL_RENDERER` says `Adreno (TM) 22`), OpenGL ES 3.2 | Mali-G52 2EE, OpenGL ES 3.2 |
| RAM | 7 508 240 kB | 3 027 716 kB |
| Android | 16, SDK 36, SELinux enforcing | 14, SDK 34 |
| Kernel | 6.1.162, pages of 4096 bytes | 6.1.141 |
| Display 0, the activity's | 1200x720, the upper panel: the 3DS top screen | 640x480, the lower panel: the bottom screen |
| Display 2, the presentation's | 960x720, the lower panel: the bottom screen | 640x480, the upper panel: the top screen |

What the port does differently there:

| Subject | On the RG DDS | Chapter |
| --- | --- | --- |
| Game code | translated by the 64-bit guest | [Native execution](04-native-execution.md) |
| Resolution | 3x, the panels' own size; the top panel is 5:3 like the 3DS's, so the view is not widened | [Graphics](06-graphics.md) |
| Vertex streams | rings, because the Adreno driver does not keep unsynchronised writes cheap | [Graphics](06-graphics.md) |
| Pictures a second | 60 by default | [Native execution](04-native-execution.md#picture-in-between-lever) |
| Motion sensor | the panels are upright by nature, so the axes are turned | [Boundary and app](08-boundary-and-app.md) |
| Settings screen | 3x and 3DS, no 4:3 switch | [Boundary and app](08-boundary-and-app.md#settings) |

Android 16 halves the composition rate for content at 30 pictures a second. The app asks for 60 Hz
with `Surface.setFrameRate` (`Main.java`).

## Constraints to design around

| Constraint | Consequence for the port |
| --- | --- |
| Four Cortex-A55 cores, no big core | One guest core and one render thread must each fit in their budget. Performance work is per-thread CPU work. |
| 64-bit-only user space, 64-bit-only GPU driver | Two processes and a boundary. The HLE lives with the game code. |
| A 32-bit `svc` runs an arbitrary Linux system call | Every kernel call site is rewritten before the game starts, with a seccomp filter as the safety net. |
| ARMv8 has no VFP short-vector mode | Correct only because the game never sets `FPSCR.LEN`. |
| 2.9 GiB RAM with a 3 GB Android image | Each measured run logs the RSS of both processes in the measurement log. The ship gate is below 900 MiB. |
| Two 640x480 panels, two displays | A `Presentation` on display 2 and the activity on display 0, in one EGL share group. The 320x240 bottom screen is scaled 2.0x. The 400x240 top screen does not fit 640x480 at one scale factor, so the full-panel lever widens the game's view. |
| The firmware allows 32-bit programs, the exec from an app, and no app seccomp filter | The design rests on this firmware. A firmware update can break it. |

## Sources

- `docs/device-rgds.md`: identity, compute, displays and their order, touch controllers, thermal zones, frequency tables, sensors, constraints
- `tools/device-measure.sh`: how a measured device run finds the device and logs clocks, temperatures and memory
- `app/jni/blit.h`: which screen goes to which panel
