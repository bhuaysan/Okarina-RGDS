# Device: Anbernic RG DS (measured)

Not the RG DS Plus, not the RG DSXX. This is the first dual-screen Anbernic
clamshell, and the numbers below were read off the actual unit over `adb`.

## Identity

```
$ adb shell getprop ro.product.model     -> RG DS
$ adb shell getprop ro.product.device    -> rk3568_u
$ adb shell getprop ro.board.platform    -> rk356x
$ adb shell getprop ro.hardware          -> rk30board
$ adb shell getprop ro.build.version.*   -> 14 / SDK 34
$ adb shell getprop ro.product.cpu.abi   -> arm64-v8a
```

## Compute

| Item | Value |
| --- | --- |
| CPU | Rockchip RK3568, 4x Cortex-A55, up to 2.0 GHz (`nproc` = 4) |
| GPU | ARM Mali-G52 2EE (`ro.hardware.egl = mali`) |
| GLES | 3.2 (`ro.opengles.version = 196610`), `ro.hwui.use_vulkan = true` |
| RAM | 3 027 716 kB total; ~1.9 GiB available idle; `dalvik.vm.heapsize = 512m` |

No big.LITTLE: all four cores are A55. Do not assume a "big core" escape hatch;
budget single-thread performance accordingly.

## Displays (the important part)

Two real Android displays, both 640x480 @ 60.000004 Hz:

```
mDisplayId=0  "Built-in Screen"  640x480  INTERNAL  density 160  touch INTERNAL
mDisplayId=2  "HDMI Screen"      640x480  EXTERNAL  density 213  touch EXTERNAL
                                       FLAG_PRESENTATION present
```

Which panel is which (the owner's look, 2026-11-26, ledger A168; A103 invalidated):
display 0 is the **lower** panel and display 2 the **upper** one. So the 3DS top
screen is a `Presentation` on `displayId=2` and the bottom screen is the activity's
own window on display 0 (`app/src/dev/okarina/app/Main.java`,
`TOP_ON_PRESENTATION`). `dumpsys input` maps `gt9xx-0` to display 0 and `gt9xx-1` to
display 2; a finger on the lower panel reaches the activity on display 0 and the guest (H5, owner
2026-11-27; A181).
What the app does:
1. take the presentation display once at its start (`DisplayManager.getDisplays(DISPLAY_CATEGORY_PRESENTATION)`);
   without one it logs `FAIL no presentation display` and goes no further — there is no
   single-display fallback and no display listener,
2. create the `Presentation` on that display,
3. scale touch `(x, y) from 640x480` on display 0 to the guest `320x240` bottom screen,
4. keep both surfaces in one EGL share group so the PICA framebuffers can be
   shared between them (single GL context, two windows).

`wm size` reports `640x480` / density 160 for the default display only.

## adb recipes

```bash
export PATH="$PATH:$HOME/Tools/android-sdk/platform-tools"

adb devices -l
adb shell dumpsys display | grep -E "DisplayDeviceInfo|mDisplayId"
adb shell dumpsys SurfaceFlinger --latency <Surface>   # frame timing
adb shell dumpsys gfxinfo <pkg>                        # jank
adb shell dumpsys thermalservice                       # throttling baseline
adb shell "cat /sys/class/thermal/thermal_zone*/temp"  # per-zone temperature
adb shell perfetto -o /data/misc/perfetto-traces/t.pftrace -t 10s sched freq idle
adb pull /data/misc/perfetto-traces/t.pftrace
```

## Thermal limits and frequency tables (round 150, item 105)

- Zones: soc-thermal (zone0, power_allocator, sustainable_power 905, k_po 92, k_pu 185):
  trip 0 75.0 °C passive, trip 1 85.0 °C passive, trip 2 115.0 °C critical (hyst 2 °C);
  bound cooling devices cpufreq-cpu0 and devfreq-fde60000.gpu on trip 1, weight 1024 each.
  gpu-thermal (zone1): trip 0 115.0 °C critical only. battery (zone2): no trip points.
- CPU: one policy (cpus 0-3), 408/600/816/1104/1416/1608/1800/1992 MHz, governor performance:
  cur = max = 1992 MHz at rest and under the game.
- GPU (devfreq fde60000.gpu, Mali-G52): 200/300/400/600/700/800 MHz, governor performance, 800 MHz.
- Cooling devices: cooling_device0 cpufreq-cpu0 (max state 7), cooling_device1 devfreq-rkvdec
  (max 0), cooling_device2 devfreq-gpu (max 5).
- "Throttled" reads on this unit as any of: cpufreq policy0 scaling_max_freq < 1992000,
  devfreq gpu max_freq < 800000000, cooling_device0 or 2 cur_state > 0, Thermal Status > 0.
  The soc-thermal passive trip at 75 °C is the first that can act.
- Measured: the game (title, 25 min, ship layout) peaks at 66.3 °C GPU / 67.5 °C SoC, ~8 °C under
  the first trip; scene runs from 50 °C end at 57-59 °C. Read GPU temperature from sysfs gpu-thermal.
- com.cghs.stresstest is a system app that stays resident after `am force-stop`.

## Constraints to design around

* 2.9 GiB RAM with a 3 GB Android image: RSS is read per measured run into `docs/perf.md` (P5's gate: < 900 MiB); nothing enforces it automatically.
* Plastic clamshell + RK3568: no run has throttled so far (ROADMAP D55); a measured run still logs temperature and Thermal Status, and the 20-minute throttle run is made once at the ship gate.
* BSP Mali driver: the renderer needs an OpenGL ES 3.2 context, which this driver gives; Vulkan is not used (ROADMAP D5).
* Hall switch (lid) exists -> map lid close to `apt` suspend.
* Motion sensors (dumpsys sensorservice, 2026-12-04): Rockchip `gyro` (android.sensor.gyroscope, fixed
  200 Hz, ~148 Hz observed, bias ~0.01 rad/s not removed by the driver) and `Accel Sensor` (≤ 100 Hz).
  The IMU sits in the **lower half**: gravity is the same with the lid fully open or at ~30°, and its
  axes are the lower panel's natural Android frame (flat: +Z up; play hold ~44°: +Y and +Z; standing
  on the left edge: +X up). Held like a 3DS (lower half facing up): yaw = ∫ωz, pitch = ∫ωx, roll = ∫ωy (owner test, round 213).

## Running the real program with `--romfs` (since round 029)

The owner's container is on the device at `/data/local/tmp/oot3ds/oot3d.cci`. It was
approved on 2026-11-25, is read-only in use, and its sha256 was checked against the host
copy. Take the range from `romtool romfs-range <host .cci>` and replace the file part with
the device path:

```
D=/data/local/tmp/oot3ds
adb shell "chmod 755 $D/guest"
adb shell "cd $D && ./guest code.elf --romfs $D/oot3d.cci:0x2fd800:0x1c00c3f0 --frames 60 > run.txt 2>&1; echo exit=\$?"
adb shell "tail -n 13 $D/run.txt"
```

Since round 055 the game runs its main loop without end; `--frames 60` ends it with
`guest: END after 60 frames` and exit 4 (`docs/guest-process.md` section 3). Never run the
real program on the device without `--frames`: no time limit stops it there.

The range above is the USA dump's. For the EUR or JPN `.3ds` take it from
`sh tools/rom-range.sh "<host .3ds>"` (`tools/device-measure.sh` takes it as
`ROMFS_RANGE=<offset>:<size>`), and the image from that region's `romtool import`.

`sh tools/device-accept.sh <commit> <run>` is the standard device run in one script (the guest suite 10x,
the real program 3x, the app and its depth check; `.claude/skills/oot-orchestrate/briefs/device.md`).

The host equivalent is
`sh tools/run-guest.sh build/import/code.elf 30 build/guest/guest --romfs "<host .cci>:0x2fd800:0x1c00c3f0" --frames 60`.
The synthetic tests take `--romfs romfs.bin:0x1000:0x1800` (`tests/guest/build.sh` makes it).
