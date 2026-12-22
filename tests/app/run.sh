#!/bin/sh
# tests/app: the app's host tests (app/jni over the stand-ins of tests/app/fake.h; app/push-game.sh).
# Run by tests/run.sh, or alone: sh tests/app/run.sh
. "$(dirname "$0")/../lib.sh"

# --- round 092 (ROADMAP item 73): the device path's host tests, no device and no NDK ------------
# The app's extras checks (cut out of app/jni/app.cpp) and app/push-game.sh against a fake adb.
if sh tests/app/check-extras.sh "$FIX/app-extras" 2>&1 | tee "$FIX/app-extras.txt" | grep -qx 'EXTRAS CHECK: PASS 55 cases'; then
  echo "ok:   the app's extras checks refuse each bad name and accept the good ones (55 cases, input script, state and the packaged RomFS included)"
else
  echo "FAIL: the app's extras checks:"; sed 's/^/      /' "$FIX/app-extras.txt"; fail=1
fi
if sh tests/app/check-push-game.sh "$FIX/app-push" 2>&1 | tee "$FIX/app-push.txt" | grep -qx 'PUSH-GAME CHECK: PASS'; then
  echo "ok:   app/push-game.sh passes only on equal md5s (fake adb: fresh, repeat, stale, missing, damaged, no adb; input scripts, bad input names)"
else
  echo "FAIL: app/push-game.sh:"; sed 's/^/      /' "$FIX/app-push.txt"; fail=1
fi

# --- round 150 (ROADMAP item 104): tools/recording.sh pull against a fake adb, its filter, a replay with no frame
if sh tests/app/check-recording.sh "$FIX/app-recording" 2>&1 | tee "$FIX/app-recording.txt" | grep -qx 'RECORDING CHECK: PASS'; then
  echo "ok:   tools/recording.sh pulls the newest recording or one by name (record, save, the compared log lines only), refuses bad names, an existing destination, no recording, no adb; a replay needs a frame"
else
  echo "FAIL: the recording check:"; sed 's/^/      /' "$FIX/app-recording.txt"; fail=1
fi

# --- round 143: BACK during a run moves the task to the back (source check; Java is not run here)
if sh tests/app/check-back.sh 2>&1 | tee "$FIX/app-back.txt" | grep -qx 'BACK CHECK: PASS'; then
  echo "ok:   BACK during a run is HOME (moveTaskToBack), reached by the API 33 callback, the manifest opt-in and onBackPressed"
else
  echo "FAIL: the BACK check:"; sed 's/^/      /' "$FIX/app-back.txt"; fail=1
fi
# --- item 126: start() has the same parameters in Main.java, app_android.cpp and t_app.cpp, the last the
# intent's stop_frame (source check; JNI binds by name, a missing argument shifts the rest)
if python3 tests/app/check-jni-start.py >"$FIX/app-jni-start.txt" 2>&1 && grep -q '^JNI START CHECK: PASS' "$FIX/app-jni-start.txt"; then
  echo "ok:   start() across the JNI line: Main.java, app_android.cpp and t_app.cpp take the same $(sed -n 's/^JNI START CHECK: PASS \([0-9]*\) parameters$/\1/p' "$FIX/app-jni-start.txt") parameters, the last two the intent's --ei stop_frame and pica_stop_frame (default 0)"
else
  echo "FAIL: the JNI start check:"; sed 's/^/      /' "$FIX/app-jni-start.txt"; fail=1
fi
# --- item 147 slice 2a (D63): the app's core (app/jni/app.cpp) compiles on the host with no
# Android include path and pulls in no Android header (a Linux host program reuses it)
if sh tests/app/check-core-portable.sh "$FIX/app-core-portable" >"$FIX/app-core-portable.txt" 2>&1 &&
   grep -q '^CORE PORTABLE CHECK: PASS' "$FIX/app-core-portable.txt"; then
  echo "ok:   the app's core without Android: app.cpp compiles on the host with only its own include paths, none of its $(sed -n 's/^CORE PORTABLE CHECK: PASS \([0-9]*\) headers$/\1/p' "$FIX/app-core-portable.txt") headers an Android one (no android/, aaudio/, jni.h, native window)"
else
  echo "FAIL: the app's core without Android:"; sed 's/^/      /' "$FIX/app-core-portable.txt"; fail=1
fi
# --- item 168: the links before play without Android (app/jni/shader_link.cpp, shared by
# shaders.cpp's JNI and okarina-linux's shaders_linux.cpp), the same check.
if sh tests/app/check-core-portable.sh "$FIX/app-shader-link-portable" app/jni/shader_link.cpp >"$FIX/app-shader-link-portable.txt" 2>&1 &&
   grep -q '^CORE PORTABLE CHECK: PASS' "$FIX/app-shader-link-portable.txt"; then
  echo "ok:   the links before play without Android: shader_link.cpp compiles on the host with only the core's include paths, no Android header"
else
  echo "FAIL: the links before play without Android:"; sed 's/^/      /' "$FIX/app-shader-link-portable.txt"; fail=1
fi
# --- item 147 slice 2b (D63): okarina-linux cross-built for aarch64 glibc in the arm64 container
# (tools/linux/build.sh), loaded there: an AArch64 ELF that prints its usage and refuses a device
# without KMS by name. Skipped by name where the container image is missing.
if ! sh tools/linux/build.sh --check >/dev/null 2>&1; then
  echo "skip: okarina-linux cross-build: no arm64 container"
elif sh tools/linux/build.sh build/linux-arm64 >"$FIX/app-linux-build.txt" 2>&1 &&
     grep -q '^usage: okarina-linux ' "$FIX/app-linux-build.txt" &&
     grep -q '^FAIL kms: /dev/null has no KMS resources' "$FIX/app-linux-build.txt" &&
     [ "$(python3 -c 'import sys; d=open(sys.argv[1],"rb").read(20); print(d[:4]==b"\x7fELF" and d[4]==2 and int.from_bytes(d[18:20],"little")==183)' build/linux-arm64/okarina-linux)" = True ]; then
  echo "ok:   okarina-linux cross-built for aarch64 glibc (arm64 Debian 12 container): an AArch64 ELF that runs there, prints its usage and refuses a device without KMS by name"
else
  echo "FAIL: okarina-linux cross-build:"; sed 's/^/      /' "$FIX/app-linux-build.txt" | tail -n 12; fail=1
fi
# --- item 160 (D61): the game and the builder settle the shared folder before they touch or make
# Okarina-RGDS/, and stop on its refusal (source check; SharedFolderTest checks the rule itself)
if python3 tests/app/check-shared-folder-order.py >"$FIX/app-shared-order.txt" 2>&1 &&
   [ "$(tail -n 1 "$FIX/app-shared-order.txt")" = "SHARED FOLDER ORDER: PASS" ]; then
  echo "ok:   the shared folder settled first: Main.startRun settles (and returns on a refusal) before sharedSaveDir/importedRomfs/showImport, settleFolder refuses with the words, BuilderScreen.env settles before it lists the dumps and hands the refusal to Flow"
else
  echo "FAIL: the shared folder order check:"; sed 's/^/      /' "$FIX/app-shared-order.txt"; fail=1
fi

# --- round 104 (docs/reviews/196): the app's audio resampler, 32728 -> 48000 Hz -------------------
# (tests/app/t_resample.cpp over app/jni/resample.h, the header the app's AAudio callback runs):
# refused rates, equal rates, every frame against linear interpolation at its exact position,
# a stream cut into calls equal to one call, exact rate over 10 s, a 1000 Hz tone kept at 1000 Hz.
set +e
timeout -s KILL 60 "$BUILD/app/t_resample" >"$FIX/t_resample.txt" 2>&1; trs=$?
set -e
if [ "$trs" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_resample.txt")" = "PASS resample" ]; then
  echo "ok:   the app's audio resampler: rates, identity, values, chunks, exact rate, frequency (t_resample)"
else
  echo "FAIL: t_resample (exit $trs):"; sed 's/^/      /' "$FIX/t_resample.txt"; fail=1
fi

# --- round 105 (docs/reviews/197): the app's audio sink on the host ----------------------------
# (tests/app/t_audio_sink.cpp over app/jni/audio.cpp with the AAudio stand-in, tests/app/fake.h):
# one process per case, each with its own boundary file.
AS=$FIX/audio-sink; rm -rf "$AS"; mkdir -p "$AS"
nas=0; bas=""
for c in play open-fails reopen error-in-reopen second-run late-error late-error-reused stop-in-reopen pause reopen-reused pause-next-run reopen-fails fade callback-times; do
  set +e
  timeout -s KILL 30 "$BUILD/app/t_audio_sink" "$c" "$AS" >"$AS/$c.txt" 2>&1; ras=$?
  set -e
  if [ "$ras" -eq 0 ] && [ "$(tail -n 1 "$AS/$c.txt")" = "PASS $c" ]; then nas=$((nas + 1)); else bas="$bas $c"; fi
done
if [ -z "$bas" ]; then
  echo "ok:   the app's audio sink: play, a failed open, a reopen after an error, an error during the reopen, a second run, a late error of the last run (also at a reused address), stop() during a reopen, a pause, a reopen at the old address, a pause left by the last run, a failed reopen, fades at every start, pause and underrun, every callback's time counted (p50, p95, max) ($nas cases, t_audio_sink)"
else
  echo "FAIL: t_audio_sink:$bas"; for c in $bas; do sed 's/^/      /' "$AS/$c.txt" | tail -n 8; done; fail=1
fi
# --- round 128 (blocker 94): the app's own directories are 0700 and its own (private_dir.h) ------
set +e
timeout -s KILL 60 "$BUILD/app/t_private_dir" "$FIX" >"$FIX/t_private_dir.txt" 2>&1; tpd=$?
set -e
if [ "$tpd" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_private_dir.txt")" = "PASS private_dir" ]; then
  echo "ok:   the app's private directories: made 0700, six wider modes repaired to 0700, a symlink / dangling link / file / foreign uid / missing parent refused (t_private_dir); in the app's run: a 0777 save dir or shader cache repaired with one log line, a symlinked save dir stops the start by name, a symlinked shader cache runs uncached; item 140: the shared save folder only in the shape Main.java makes (2 taken, 14 refused), made when missing, any mode taken, a symlink / file / missing parent refused; the states folder Okarina-RGDS/states beside it, a path too long refused; item 126: the logs folder Okarina-RGDS/logs beside it, the end log's name, the guest log's last 64 KiB and the END line, a second log in a second past a planted symlink, the ten newest kept (a clock set back too), a symlinked or missing logs folder refused"
else
  echo "FAIL: t_private_dir (exit $tpd):"; sed 's/^/      /' "$FIX/t_private_dir.txt"; fail=1
fi

# --- round 150 (ROADMAP item 104): the recording's files (tests/app/t_record.cpp over app/jni/record.h)
set +e
timeout -s KILL 60 "$BUILD/app/t_record" "$FIX" >"$FIX/t_record.txt" 2>&1; trc=$?
set -e
if [ "$trc" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_record.txt")" = "PASS record" ]; then
  echo "ok:   the recording's files: named by the start time, the save copied (0600/0700, any depth, a symlink left out), a tree deleted without following a link, the newest kept and other names left alone (t_record)"
else
  echo "FAIL: t_record (exit $trc):"; sed 's/^/      /' "$FIX/t_record.txt" | tail -n 12; fail=1
fi

# --- round 150 (ROADMAP item 110): R3's counter on a synthetic display clock (tests/app/t_counter.cpp over app/jni/counter.h)
set +e
timeout -s KILL 60 "$BUILD/app/t_counter" >"$FIX/t_counter.txt" 2>&1; tco=$?
set -e
if [ "$tco" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_counter.txt")" = "PASS counter" ]; then
  echo "ok:   R3's counter on a synthetic 60 Hz display clock: 30, 60 and 24 new pictures a second, nothing before the first whole second, 0 in a stall, a late present time not counted; its digits in the bar above the top image (t_counter)"
else
  echo "FAIL: t_counter (exit $tco):"; sed 's/^/      /' "$FIX/t_counter.txt" | tail -n 12; fail=1
fi

# --- ROADMAP item 131 (D43): the stick clicks' chords (tests/app/t_chord.cpp over app/jni/chord.h)
set +e
timeout -s KILL 60 "$BUILD/app/t_chord" >"$FIX/t_chord.txt" 2>&1; tch=$?
set -e
if [ "$tch" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_chord.txt")" = "PASS chord" ]; then
  echo "ok:   the stick clicks: L3 alone a mark and R3 alone the counter at their release, L3+R3 a save and SELECT+L3+R3 a load at the press that completes the chord, once while held, a new edge again, SELECT kept from the game while a load's chord holds it (t_chord)"
else
  echo "FAIL: t_chord (exit $tch):"; sed 's/^/      /' "$FIX/t_chord.txt" | tail -n 12; fail=1
fi

# --- The in-game menu without the run (tests/app/t_menu.cpp over app/jni/menu.h and png_store.h)
mkdir -p "$FIX/menu"
set +e
timeout -s KILL 60 "$BUILD/app/t_menu" "$FIX/menu" >"$FIX/t_menu.txt" 2>&1; tmn=$?
set -e
if [ "$tmn" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_menu.txt")" = "PASS menu" ]; then
  echo "ok:   the in-game menu: the list wraps, A on Resume, B and the menu key close it, a finger on three canvases (the row under it chosen, its value's halves, a second tap to save or load), a slot's picture made, kept, read back and shown in the top screen's middle, the slot chosen on either savestate entry, each setting told and kept in its range, the game language offered per region as title.cpp has it, Quit game only at the second A, the settings file read back with bad lines left out, every line within the RG DS Plus's 40 columns, the chosen row and the top's bars painted, the screenshot's PNG read back block by block (t_menu)"
else
  echo "FAIL: t_menu (exit $tmn):"; sed 's/^/      /' "$FIX/t_menu.txt" | tail -n 12; fail=1
fi

# --- ROADMAP item 128 (D42): aiming by motion's pure half (tests/app/t_motion.cpp over app/jni/motion_core.cpp)
set +e
timeout -s KILL 60 "$BUILD/app/t_motion" >"$FIX/t_motion.txt" 2>&1; tmo=$?
set -e
if [ "$tmo" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_motion.txt")" = "PASS motion" ]; then
  echo "ok:   aiming by motion: 90 degrees about each axis within 2^-16 degree on jittered timestamps (yaw +Z, pitch +X, roll +Y), a biased noisy device at rest drifting under 0.5 degree in 60 s, a slow turn in the first still window refused or replaced by the windows at rest (never locked), a gap over 50 ms not integrated, the fraction carried, the wrap, sensitivity, inversion, enable; falsify round 211: a linear ramp of rate exact (the trapezoid), a slow yaw after the bias's estimate a turn, not bias; re-review: an offset step after 150 s at rest re-estimated within 60 s, a slow turn broken by short holds and disagreeing slow pans never made a bias; item 133: the gravity none before an event, 1 g as 512 in the sensor's own axes, low-passed with tau 50 ms on the events' times, a reanchor taking the next event as is, clamped, none with enable off (t_motion)"
else
  echo "FAIL: t_motion (exit $tmo):"; sed 's/^/      /' "$FIX/t_motion.txt" | tail -n 12; fail=1
fi

# --- round 151 (ROADMAP item 106, D31 part 1): the on-time count (tests/app/t_ontime.cpp over app/jni/ontime.h)
set +e
timeout -s KILL 60 "$BUILD/app/t_ontime" >"$FIX/t_ontime.txt" 2>&1; tot=$?
set -e
if [ "$tot" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_ontime.txt")" = "PASS ontime" ]; then
  echo "ok:   the on-time count: a picture on time when its refreshes equal its guest VBlanks, late (and by 2+) or early otherwise, a game gap of 4+ VBlanks a load pause left out of the share; on a synthetic 30 fps stretch (t_ontime)"
else
  echo "FAIL: t_ontime (exit $tot):"; sed 's/^/      /' "$FIX/t_ontime.txt" | tail -n 12; fail=1
fi

# --- ROADMAP item 141 slice 2: the program list linked before play (tests/app/t_shader_prep.cpp
# over app/jni/shader_prep.h, stand-in driver, list and links)
SP=$FIX/shader-prep; rm -rf "$SP"; mkdir -p "$SP"
set +e
timeout -s KILL 60 "$BUILD/app/t_shader_prep" "$SP" >"$FIX/t_shader_prep.txt" 2>&1; tsp=$?
set -e
if [ "$tsp" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_shader_prep.txt")" = "PASS shader_prep" ]; then
  echo "ok:   the links before play: the stamp names the build, GL_RENDERER and GL_VERSION (any change relinks, a match makes no list and shows no screen), written only for a whole list whose every program linked (undecoded materials, a failed link, a stop, no driver or no list: none); a stop ends its prepare and earlier ones only, also when it arrives late, during the next one (item 124); 4 threads take each job once, job 0 first (t_shader_prep)"
else
  echo "FAIL: t_shader_prep (exit $tsp):"; sed 's/^/      /' "$FIX/t_shader_prep.txt" | tail -n 12; fail=1
fi

# --- round 149 (ROADMAP item 103): the app's blit on the host's GLES 3.2 (tests/app/g_blit.cpp
# over app/jni/blit.h): the placement, and every pixel at 1.6x and 2.0x (sharp, ROADMAP H10).
set +e
timeout -s KILL 60 "$BUILD/app/g_blit" >"$FIX/g_blit.txt" 2>&1; tgb=$?
set -e
if [ "$tgb" -eq 0 ] && [ "$(tail -n 1 "$FIX/g_blit.txt")" = "PASS blit" ]; then
  echo "ok:   the app's blit: top 640x384 at y=48 and bottom 640x480 on 640x480 surfaces (and other sizes), every pixel sharp (nearest, ROADMAP H10) at 1.6x and exact pixel doubling at 2.0x, and the panels' 640x384 and 640x480 images (native resolution) drawn 1:1 there, and the 2x top's 800x480 box-filtered onto its 640x384 place; with the panel lever (S23) the top filling its surface, each axis by the same rule, also the 2x top box-filtered along x (g_blit)"
else
  echo "FAIL: g_blit (exit $tgb):"; sed 's/^/      /' "$FIX/g_blit.txt" | tail -n 12; fail=1
fi

if sh tests/app/check-screen.sh "$BUILD/app/g_blit" "$FIX/app-screen" 2>&1 | tee "$FIX/app-screen.txt" | grep -qx 'SCREEN-CHECK CHECK: PASS'; then
  echo "ok:   app/screen-check.py --size scales the host image as the blit does, exactly at 1.6x and 2.0x; 1:1, a row off, a wrong or bad size refused"
else
  echo "FAIL: the screen-check check:"; sed 's/^/      /' "$FIX/app-screen.txt" | tail -n 12; fail=1
fi

# --- round 149: the touch mapping under the ship layout (tests/app/t_touch.cpp over app/jni/input.h)
set +e
timeout -s KILL 60 "$BUILD/app/t_touch" >"$FIX/t_touch.txt" 2>&1; ttc=$?
set -e
if [ "$ttc" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_touch.txt")" = "PASS touch" ]; then
  echo "ok:   the touch mapping: every point of the 640x480 lower panel at 2.0x is bottom-screen pixel (x/2, y/2), the last row and column included, a point off it no touch; other placements exact against an oracle; item 146: the stick clamped by length, a full diagonal at radius 156, never (156, 156) (t_touch)"
else
  echo "FAIL: t_touch (exit $ttc):"; sed 's/^/      /' "$FIX/t_touch.txt" | tail -n 12; fail=1
fi

# --- item 147 slices 5-6 (D64): the BananaOS launch - okarina-import, pick.sh, install.sh, package.sh
if sh tests/app/check-banana.sh "$BUILD/app/okarina-import" "$FIX/banana" >"$FIX/banana.txt" 2>&1; then
  grep '^ok:' "$FIX/banana.txt"
else
  echo "FAIL: tests/app/check-banana.sh:"; grep -v '^ok:' "$FIX/banana.txt" | sed 's/^/      /' | tail -n 12; fail=1
fi
# --- item 147 slice 2b (D63): okarina-linux's panels and command line (tests/app/t_linux_kms.cpp
# over app/linux/kms.cpp with a fake device, tests/app/t_linux_cli.cpp over app/linux/cli.cpp)
set +e
timeout -s KILL 60 "$BUILD/app/t_linux_kms" >"$FIX/t_linux_kms.txt" 2>&1; tlk=$?
timeout -s KILL 60 "$BUILD/app/t_linux_cli" >"$FIX/t_linux_cli.txt" 2>&1; tlc=$?
timeout -s KILL 60 "$BUILD/app/t_linux_text" >"$FIX/t_linux_text.txt" 2>&1; tlt=$?
mkdir -p "$FIX/linux-prelink"
timeout -s KILL 60 "$BUILD/app/t_linux_prelink" "$FIX/linux-prelink" >"$FIX/t_linux_prelink.txt" 2>&1; tlpl=$?
mkdir -p "$FIX/shader-link"; rm -rf "$FIX/shader-link/files"
timeout -s KILL 60 "$BUILD/app/t_shader_link" "$FIX/shader-link" >"$FIX/t_shader_link.txt" 2>&1; tshl=$?
timeout -s KILL 60 "$BUILD/app/t_linux_evdev" >"$FIX/t_linux_evdev.txt" 2>&1; tle=$?
timeout -s KILL 60 "$BUILD/app/t_linux_evdev_edges" >"$FIX/t_linux_evdev_edges.txt" 2>&1; tlee=$?
timeout -s KILL 60 "$BUILD/app/t_linux_clock" >"$FIX/t_linux_clock.txt" 2>&1; tlx=$?
timeout -s KILL 60 "$BUILD/app/t_linux_log" >"$FIX/t_linux_log.txt" 2>&1; tll=$?
mkdir -p "$FIX/guest-file"
timeout -s KILL 60 "$BUILD/app/t_guest_file" "$FIX/guest-file" >"$FIX/t_guest_file.txt" 2>&1; tgf=$?
mkdir -p "$FIX/linux-audio"
timeout -s KILL 60 "$BUILD/app/t_linux_audio" "$FIX/linux-audio" >"$FIX/t_linux_audio.txt" 2>&1; tla=$?
# t_linux_core measures time on the host's clock beside the other areas, so a run that fails is run
# once more, as t_app's timing cases below: a host that stops the test for 30 ms breaks its cadence
# (measured 2026-12-19). A run that fails twice is a failure, and the retry is named in the output.
# linux_core DIR OUT [options]: the test's exit code in $lcr, its output in OUT (the first in OUT.first).
LC_RETRIED=""
linux_core() {
  lcd=$1; lco=$2; shift 2
  mkdir -p "$FIX/$lcd"
  timeout -s KILL 60 "$BUILD/app/t_linux_core" "$FIX/$lcd" "$BUILD/app/fake_guest" "$@" >"$lco" 2>&1; lcr=$?
  [ "$lcr" -ne 0 ] || return 0
  cp "$lco" "$lco.first"; LC_RETRIED="$LC_RETRIED $lcd"
  timeout -s KILL 60 "$BUILD/app/t_linux_core" "$FIX/$lcd" "$BUILD/app/fake_guest" "$@" >"$lco" 2>&1; lcr=$?
}
linux_core linux-core "$FIX/t_linux_core.txt"; tlr=$lcr
# ROADMAP item 147 (the RG DS Plus's p5-scene2 at 12 fps): native 2, both held flips together
# (--flip 1), the bottom's vblanks 3.9 ms after the top's, 6 ms of work a replayed frame.
linux_core linux-core-pair "$FIX/t_linux_core_pair.txt" 2 1 3900000 6; tlp=$lcr
# Falsify round 299 (core::Start::pace 1, okarina-linux's): the same, the game drawing every third
# guest VBlank with one load pause.
linux_core linux-core-pace3 "$FIX/t_linux_core_pace3.txt" 2 1 3900000 6 3; tl3=$lcr
# Falsify round 318: the base run with core::Start::preload_reserve_mb 0 (no bound on the preload).
linux_core linux-core-unbounded "$FIX/t_linux_core_unbounded.txt" unbounded; tlu=$lcr
set -e
if [ "$tlk" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_kms.txt")" = "PASS linux_kms" ]; then
  echo "ok:   okarina-linux's panels: top DSI-2 and bottom DSI-1 (or the connectors named, card0- names too), each in its preferred mode on a CRTC of its own (the one driving it now first); a missing, unconnected or doubly named connector, no mode and no free CRTC refused by name; the mode set on a panel's first present, a page flip after, the last flip waited for and its buffer given back (two held), both panels' flips interleaved, a flip that never completes, a refused mode set (DRM master), flip and framebuffer named, the release clean; with --flip 2 the held flips submitted by a thread of their own, a refused one named and failing the next present, one answered with EBUSY tried again for a bounded time without keeping the other panel's back, a release taking one back before its time (t_linux_kms)"
else
  echo "FAIL: t_linux_kms (exit $tlk):"; sed 's/^/      /' "$FIX/t_linux_kms.txt" | tail -n 12; fail=1
fi
if [ "$tle" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_evdev.txt")" = "PASS linux_evdev" ]; then
  echo "ok:   okarina-linux's input over fake evdev devices: the RG DS Plus's devices by capability (joypad, the touchscreen at fe5e0000.i2c, lid, adc-keys home; volume, power and jack left alone), the joypad's buttons, d-pad and hat as Android maps them, a packet only at SYN_REPORT, a split record, the stick as the circle pad, L3/R3, the touch onto the drawn image and none off it, SYN_DROPPED released, the lid as SLEEP with the buttons released, the home key ends the run only when held 1.5 s (a short press, a repeat, a lid closed, SYN_DROPPED and a device gone while held end nothing), a device gone named with what it held released (t_linux_evdev)"
else
  echo "FAIL: t_linux_evdev (exit $tle):"; sed 's/^/      /' "$FIX/t_linux_evdev.txt" | grep -v '^      log: ' | tail -n 12; fail=1
fi
if [ "$tlee" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_evdev_edges.txt")" = "PASS linux_evdev_edges" ]; then
  echo "ok:   falsify round 305: SELECT+L3+R3 in one packet loads, never saves; a touchscreen's last value is the image's last pixel; the lid opened tells the game nothing; the hat's d-pad released when the joypad goes; a finger put down again where it was lifted touches (t_linux_evdev_edges)"
else
  echo "FAIL: t_linux_evdev_edges (exit $tlee):"; sed 's/^/      /' "$FIX/t_linux_evdev_edges.txt" | grep -v '^      log: ' | tail -n 12; fail=1
fi
if [ "$tlx" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_clock.txt")" = "PASS linux_clock" ]; then
  echo "ok:   okarina-linux's display clock on a fake DRM device: a flip's event time is its picture's present time (a mode set's not known, a refused flip never shown), the mode's frame and blanking the timing, a flip held to the refresh the core chose (100 ms at most, named), missed vblanks counted late and 2+, a refresh early early, a load pause apart (ontime.h), event times not CLOCK_MONOTONIC refused by name (t_linux_clock)"
else
  echo "FAIL: t_linux_clock (exit $tlx):"; sed 's/^/      /' "$FIX/t_linux_clock.txt" | tail -n 12; fail=1
fi
if [ "$tll" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_log.txt")" = "PASS linux_log" ]; then
  echo "ok:   okarina-linux's log while its write hangs: the callers go on, the lines whole and in order, also from four threads; a full ring drops and counts them where they are missing and still takes the END line; exit, SIGTERM, SIGSEGV and abort empty it first (t_linux_log)"
else
  echo "FAIL: t_linux_log (exit $tll):"; sed 's/^/      /' "$FIX/t_linux_log.txt" | tail -n 12; fail=1
fi
if [ "$tla" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_audio.txt")" = "PASS linux_audio" ]; then
  echo "ok:   okarina-linux's sound over a fake ALSA PCM: the guest paced at the DSP's real rate (204.55 audio frames a second +-10 %) by the sink's blocking writes, faded in with no step; underruns and their silence counted and ramped; the device's underrun recovered as an xrun; a lost device named, the guest still paced by the clock and every period counted silent; pause faded out, dropped, nothing read, resumed faded in; an unconfigured, refused or misshapen device named (t_linux_audio)"
else
  echo "FAIL: t_linux_audio (exit $tla):"; sed 's/^/      /' "$FIX/t_linux_audio.txt" | tail -n 12; fail=1
fi
if [ "$tgf" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_guest_file.txt")" = "PASS guest_file" ]; then
  echo "ok:   the guest's log and recording on a disk that hangs: the guest goes on, its newest lines readable from memory, the file whole and in order once the disk goes on, also after a killed guest; a symlink refused (t_guest_file)"
else
  echo "FAIL: t_guest_file (exit $tgf):"; sed 's/^/      /' "$FIX/t_guest_file.txt" | tail -n 12; fail=1
fi
if [ "$tlr" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_core.txt")" = "PASS linux_core" ]; then
  echo "ok:   the core on okarina-linux's platform over a fake DRM device at 60 Hz: its MEASURE pictures on the display lines from the flips' event times, every present time known, on the grid, the queued pictures at their refresh and none earlier, on time; GPU completion and compositor times named missing (t_linux_core)"
else
  echo "FAIL: t_linux_core (exit $tlr):"; sed 's/^/      /' "$FIX/t_linux_core.txt" | grep -v '^      log: ' | tail -n 12; fail=1
fi
if [ "$tlp" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_core_pair.txt")" = "PASS linux_core" ]; then
  echo "ok:   the core on okarina-linux at native 2 with the panels 3.9 ms out of step and 6 ms of work a frame: both panels' held flips submitted together (--flip 1), every new picture two refreshes apart and on time on both panels, as at 60 Hz in step (t_linux_core 2 1 3900000 6)"
else
  echo "FAIL: t_linux_core 2 1 3900000 6 (exit $tlp):"; sed 's/^/      /' "$FIX/t_linux_core_pair.txt" | grep -v '^      log: ' | tail -n 12; fail=1
fi
if [ "$tl3" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_core_pace3.txt")" = "PASS linux_core" ]; then
  echo "ok:   okarina-linux's queueing by guest VBlanks (pace 1) with held flips: pictures the game draws 3 VBlanks apart go 3 refreshes apart and on time, none early, a load pause counted apart (t_linux_core 2 1 3900000 6 3)"
else
  echo "FAIL: t_linux_core 2 1 3900000 6 3 (exit $tl3):"; sed 's/^/      /' "$FIX/t_linux_core_pace3.txt" | grep -v '^      log: ' | tail -n 12; fail=1
fi
if [ "$tlu" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_core_unbounded.txt")" = "PASS linux_core" ]; then
  echo "ok:   falsify round 318: a preload with a reserve of 0 asks no room, logs no reserve and loads every listed pair (t_linux_core unbounded)"
else
  echo "FAIL: t_linux_core unbounded (exit $tlu):"; sed 's/^/      /' "$FIX/t_linux_core_unbounded.txt" | grep -v '^      log: ' | tail -n 12; fail=1
fi
[ -z "$LC_RETRIED" ] || echo "note: t_linux_core run a second time after a first failure (host load?):$LC_RETRIED"
if [ "$tlc" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_cli.txt")" = "PASS linux_cli" ]; then
  echo "ok:   okarina-linux's command line: the defaults (card0, DSI-2 top, DSI-1 bottom, the ship layout), every option, each refusal by name; the core's Start a player's run with sound (--audio, --audio-device) and without gyro, an absolute RomFS as the packaged one with its file as the source, a name as a file in --files (t_linux_cli)"
else
  echo "FAIL: t_linux_cli (exit $tlc):"; sed 's/^/      /' "$FIX/t_linux_cli.txt" | tail -n 12; fail=1
fi
if [ "$tlt" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_text.txt")" = "PASS linux_text" ]; then
  echo "ok:   okarina-linux's text on a panel: its own 5x7 font (95 printable glyphs, each its own, '?' for any other byte), a player's text normalised (UTF-8 as one '?'), wrapped at spaces with long words cut, drawn at its scale and margin, an overflow ending in ... (t_linux_text)"
else
  echo "FAIL: t_linux_text (exit $tlt):"; sed 's/^/      /' "$FIX/t_linux_text.txt" | tail -n 12; fail=1
fi
if [ "$tlpl" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_linux_prelink.txt")" = "PASS linux_prelink" ]; then
  echo "ok:   okarina-linux's first-start links without a device: the RomFS spec (an absolute file as given, a name in the files directory, too long refused), the stamp's build identity (FNV-1a 64 of its own file: another build relinks, the same skips, none or empty 0), the panels' progress and the reason of a list not whole (t_linux_prelink)"
else
  echo "FAIL: t_linux_prelink (exit $tlpl):"; sed 's/^/      /' "$FIX/t_linux_prelink.txt" | tail -n 12; fail=1
fi
if [ "$tshl" -eq 0 ] && [ "$(tail -n 1 "$FIX/t_shader_link.txt")" = "PASS shader_link" ]; then
  echo "ok:   the links before play on a stand-in EGL (falsify round 320): Android's EGL needs a pbuffer config and 16x16 pbuffers, okarina-linux's goes surfaceless without one; every context and surface destroyed; stamp only for a whole list that all linked; the APK's shader pack: what it has is copied and not linked, another driver's or a damaged one changes nothing (t_shader_link)"
else
  echo "FAIL: t_shader_link (exit $tshl):"; sed 's/^/      /' "$FIX/t_shader_link.txt" | tail -n 12; fail=1
fi

# --- ROADMAP item 138 (docs/builder.md): the settings file's precedence and refusals (Settings.java,
# run on the host JVM), the template APK and the hand-built player's APK.
SJ=$FIX/app-settings; rm -rf "$SJ"; mkdir -p "$SJ"
if javac --release 11 -Xlint:-options -d "$SJ" app/src/dev/okarina/app/Settings.java tests/app/SettingsTest.java >"$SJ/javac.txt" 2>&1 &&
   java -cp "$SJ" dev.okarina.app.SettingsTest >"$SJ/run.txt" 2>&1 && [ "$(tail -n 1 "$SJ/run.txt")" = "PASS settings" ]; then
  echo "ok:   the app's settings file: extra > settings.properties > constant per key, a value out of range, not a whole number or of an unknown name refused by name (also under an extra), an extra of another type refused, the unpacked code.elf current only for its stamp; the settings screen's reading of a file (2x/Panel/3DS, 4:3 by bit 3, the sensitivity clamped and snapped) and its file, all seven keys read back to its values; the step rules its rows use (left/right stop at the ends, A wraps, the resolution's segments 2x/Panel/3DS, the bar 5 % a press within 10-300; the key handling itself is checked on the device only); item 155 step 5: a built game's override file over the builder's values (extra > override > file > constant), kept over a rebuild that leaves its key, dropped by one that sets it anew, written only for changed keys (a reset removes it), a malformed one refused by name with the start on the builder's values, the shell reads none (SettingsTest)"
else
  echo "FAIL: SettingsTest:"; cat "$SJ/javac.txt" "$SJ/run.txt" 2>/dev/null | sed 's/^/      /' | tail -n 12; fail=1
fi
# ROADMAP item 141 slice 2: the screen of the links before play (Shaders.java on the host JVM).
HJ=$FIX/app-shaders; rm -rf "$HJ"; mkdir -p "$HJ"
if javac --release 11 -Xlint:-options -d "$HJ" app/src/dev/okarina/app/Shaders.java tests/app/ShadersTest.java >"$HJ/javac.txt" 2>&1 &&
   java -cp "$HJ" dev.okarina.app.ShadersTest >"$HJ/run.txt" 2>&1 && [ "$(tail -n 1 "$HJ/run.txt")" = "PASS shaders" ]; then
  echo "ok:   the screen of the links before play: shown only while the list is made or linked (a matching stamp: none), shaders.cpp's result parsed (none is a failure), the bar's per mille, its words in English and German (ShadersTest)"
else
  echo "FAIL: ShadersTest:"; cat "$HJ/javac.txt" "$HJ/run.txt" 2>/dev/null | sed 's/^/      /' | tail -n 12; fail=1
fi
# ROADMAP item 144: the import screen's logic (GameImport.java on the host JVM) and its refusals
# against the builder window's words (builder/oot3d_builder/gui.py).
GJ=$FIX/app-game-import; rm -rf "$GJ"; mkdir -p "$GJ"
if javac --release 11 -Xlint:-options -d "$GJ" app/src/dev/okarina/app/GameImport.java app/src/dev/okarina/app/SharedFolder.java tests/app/GameImportTest.java >"$GJ/javac.txt" 2>&1 &&
   java -cp "$GJ" dev.okarina.app.GameImportTest >"$GJ/run.txt" 2>&1 && [ "$(tail -n 1 "$GJ/run.txt")" = "PASS game-import" ] &&
   java -cp "$GJ" dev.okarina.app.GameImportTest dump >"$GJ/dump.txt" 2>&1 &&
   python3 -I tests/app/check-import-words.py builder/oot3d_builder/gui.py <"$GJ/dump.txt" >"$GJ/words.txt" 2>&1; then
  echo "ok:   the import screen: .cci/.3ds in any case (no hidden or .part file) sorted, the stamp counting only for the files as they are, import.cpp's result parsed (no result is no ok), German for de; each refusal in gui.py's words, English and German, a ROM's refusal titled with gui.py's rejected_title (a write failure or a cancel not) ($(tail -n 1 "$GJ/words.txt")) (GameImportTest)"
else
  echo "FAIL: GameImportTest:"; cat "$GJ/javac.txt" "$GJ/run.txt" "$GJ/words.txt" 2>/dev/null | sed 's/^/      /' | tail -n 12; fail=1
fi
# ROADMAP item 160 (D61): the shared folder OoT3D-Native/ moved once to Okarina-RGDS/ by a rename,
# refused by name when both exist or the rename fails (SharedFolder.java on real host directories).
FJ=$FIX/app-shared-folder; rm -rf "$FJ"; mkdir -p "$FJ/classes" "$FJ/roots"
if javac --release 11 -Xlint:all -Xlint:-options -Werror -d "$FJ/classes" app/src/dev/okarina/app/SharedFolder.java \
     app/src/dev/okarina/app/GameImport.java tests/app/SharedFolderTest.java >"$FJ/javac.txt" 2>&1 &&
   java -cp "$FJ/classes" dev.okarina.app.SharedFolderTest "$FJ/roots" >"$FJ/run.txt" 2>&1 &&
   [ "$(tail -n 1 "$FJ/run.txt")" = "PASS shared-folder" ]; then
  echo "ok:   the shared folder (item 160): only OoT3D-Native/ renamed to Okarina-RGDS/ (every file there, the same inode, the old name gone, a second start nothing to do), neither nothing made, both (also an empty or a file new one) refused naming both paths in English and German with nothing moved or deleted, a failed rename (read-only root) and a file under the old name refused with the old one whole (SharedFolderTest)"
else
  echo "FAIL: SharedFolderTest:"; cat "$FJ/javac.txt" "$FJ/run.txt" 2>/dev/null | sed "s/^/      /" | tail -n 12; fail=1
fi
# ROADMAP item 144 slice 4: the settings screen's words, both languages, and those that are the
# builder window's compared with builder/oot3d_builder/gui.py.
TJ=$FIX/app-settings-text; rm -rf "$TJ"; mkdir -p "$TJ"
if javac --release 11 -Xlint:-options -d "$TJ" app/src/dev/okarina/app/SettingsText.java tests/app/SettingsTextTest.java >"$TJ/javac.txt" 2>&1 &&
   java -cp "$TJ" dev.okarina.app.SettingsTextTest >"$TJ/run.txt" 2>&1 && [ "$(tail -n 1 "$TJ/run.txt")" = "PASS settings-text" ] &&
   java -cp "$TJ" dev.okarina.app.SettingsTextTest dump >"$TJ/dump.txt" 2>&1 &&
   python3 -I tests/app/check-settings-words.py builder/oot3d_builder/gui.py <"$TJ/dump.txt" >"$TJ/words.txt" 2>&1; then
  echo "ok:   the settings screen's words: every word in English and German, the window's resolution and invert labels, the settings' names and help lines gui.py's ($(tail -n 1 "$TJ/words.txt")) (SettingsTextTest)"
else
  echo "FAIL: SettingsTextTest:"; cat "$TJ/javac.txt" "$TJ/run.txt" "$TJ/words.txt" 2>/dev/null | sed 's/^/      /' | tail -n 12; fail=1
fi
# The device screens' look (item 144, docs/builder.md "The look on the device"): every text colour
# readable on each panel over the darkest and lightest pixel of the stone the app ships.
LJ=$FIX/app-look; rm -rf "$LJ"; mkdir -p "$LJ"
if javac --release 11 -Xlint:-options -d "$LJ" app/src/dev/okarina/app/Look.java tests/app/LookTest.java >"$LJ/javac.txt" 2>&1 &&
   java -cp "$LJ" dev.okarina.app.LookTest app/ui/stone-light.jpg >"$LJ/run.txt" 2>&1 && [ "$(tail -n 1 "$LJ/run.txt")" = "PASS look" ]; then
  echo "ok:   the device screens' look: text, accent text (arrows, chosen segment, also on a focused row) and the refusal's red at 4.5:1 or more, the focus ring and the bar at 3:1, on every panel over the light stone's darkest and lightest pixel, white on the accent 4.5:1 (LookTest)"
else
  echo "FAIL: LookTest:"; cat "$LJ/javac.txt" "$LJ/run.txt" 2>/dev/null | sed 's/^/      /' | tail -n 12; fail=1
fi
# --- ROADMAP item 146: the PAD words of the d-pad's hat and the keys (Pad.java, run on the host JVM)
PJ=$FIX/app-pad; rm -rf "$PJ"; mkdir -p "$PJ"
if javac --release 11 -Xlint:-options -d "$PJ" app/src/dev/okarina/app/Pad.java tests/app/PadTest.java >"$PJ/javac.txt" 2>&1 &&
   java -cp "$PJ" dev.okarina.app.PadTest >"$PJ/run.txt" 2>&1 && [ "$(tail -n 1 "$PJ/run.txt")" = "PASS pad" ]; then
  echo "ok:   the d-pad: a hat press and release batched in one motion event both reach the native half, in order; unchanged samples add nothing; keys and hat OR together; a focus loss leaves nothing held (PadTest)"
else
  echo "FAIL: PadTest:"; cat "$PJ/javac.txt" "$PJ/run.txt" 2>/dev/null | sed 's/^/      /' | tail -n 12; fail=1
fi
# --- ROADMAP item 142: the volume keys the app takes (Volume.java, run on the host JVM) --------------
VJ=$FIX/app-volume; rm -rf "$VJ"; mkdir -p "$VJ"
if javac --release 11 -Xlint:-options -d "$VJ" app/src/dev/okarina/app/Volume.java tests/app/VolumeTest.java >"$VJ/javac.txt" 2>&1 &&
   java -cp "$VJ" dev.okarina.app.VolumeTest >"$VJ/run.txt" 2>&1 && [ "$(tail -n 1 "$VJ/run.txt")" = "PASS volume" ]; then
  echo "ok:   the volume keys: UP/DOWN (not MUTE) step once per press, never on release or another key, a held key at most once per REPEAT_MS, a refused step up, the panel once per press, held or not (VolumeTest)"
else
  echo "FAIL: VolumeTest:"; cat "$VJ/javac.txt" "$VJ/run.txt" 2>/dev/null | sed 's/^/      /' | tail -n 12; fail=1
fi
if sh tests/app/check-volume-keys.sh 2>&1 | tee "$VJ/check.txt" | grep -qx 'VOLUME KEYS CHECK: PASS'; then
  echo "ok:   Main takes the volume keys before the guest's buttons and Android and steps STREAM_MUSIC with flags 0 off the UI thread, reading the volume before and after; the panel only for a refused step up, once per press, then returning (check-volume-keys.sh)"
else
  echo "FAIL: the volume keys' source check:"; sed 's/^/      /' "$VJ/check.txt"; fail=1
fi
if sh tests/app/check-template.sh "$FIX/app-template" 2>&1 | tee "$FIX/app-template.txt" | grep -qx 'TEMPLATE CHECK: PASS'; then
  echo "ok:   app/build.sh --template: package dev.okarina.game, not debuggable, assets/template.json, no libf_boundary_draw.so, unsigned and aligned; the release shell signed from it verifies; a hand-built APK with synthetic game data (romfs.bin STORED at a 4-byte aligned offset) passes apksigner verify; the developer manifest unchanged"
elif grep -qx 'TEMPLATE CHECK: SKIP.*' "$FIX/app-template.txt"; then
  echo "skip  the APK template check: $(tail -n 1 "$FIX/app-template.txt")"
else
  echo "FAIL: the template check:"; sed 's/^/      /' "$FIX/app-template.txt" | tail -n 12; fail=1
fi

# The app's run (tests/app/t_app.cpp over app/jni/app.cpp, app_android.cpp, audio.cpp and input.cpp with the
# stand-ins of tests/app/fake.h; the guest is build/app/fake_guest): one process per case.
TA=$FIX/app-run; rm -rf "$TA"; mkdir -p "$TA"
nta=0; bta=""
# Round 164: the cases that measure time (the display's pictures, the on-time and late counts, the
# refresh periods, the queue run) run with nothing else of this area beside
# them (round 291: four at a time, the three display-picture cases alone); the rest run in parallel, 2 a core, they mostly wait (each case has its own directory under $TA). Run in parallel,
# measure-display failed 1 run in 6 (item 120).
TA_SERIAL="state-behind state-behind-menu state-behind-quit measure-pictures measure-display measure-ontime measure-late measure-refresh measure-partial late-unmeasured present-queue present-queue-run present-queue-run-60 measure-gpu-done measure-gpu-margin measure-gpu-margin-1x measure-compositor measure-compositor-gpu measure-compositor-display measure-phase measure-phase-off"
TA_ALL="normal timing-first timing-second timing-grow timing-grow-fails lever exit session-fails session-fault spawn-fails guest64 guest64-foreign guest64-missing spawn-fault boundary-fails quiet quiet-stubborn slow restart activity-end pause pause-quiet pause-stop pause-early takeover takeover-paused no-surfaceless gles-lacking window-config-pick window-config-run window-config-rgba window-config-none window-config-first stop-in-startup timer-fails present-newest present-cap present-all skip-rules present-changed present-changed-behind pause-changed wake-audio wake-ring wake-held wake-nice wake-held-screen wake-held-late wake-nice-values place-nice place-cores place-both place-order place-mask skip-low skip-high skip-1 skip-2 skip-3 measure-pictures measure-display present-queue present-queue-run present-queue-run-60 measure-gpu-done measure-gpu-margin measure-gpu-margin-1x late-cause measure-compositor measure-compositor-gpu measure-compositor-display measure-compositor-off queue-phase measure-phase measure-phase-off egl-ext-order refused-extra resume-unpaused present-queue-early present-queue-late present-queue-no-timing present-queue-interval0 measure-ontime measure-late measure-refresh late-unmeasured measure-partial ship-layout defaults native-layout native-twice native-first-small native-small native-off panel-layout touch-placed-panel touch-scaled touch-lift touch-placed end-text guest-stop end-log-text stop-frame language left-out pica-stop-frame end-log-refused end-log-file save-repair save-symlink shader-repair shader-symlink record record-prune record-scripted record-nolink mark focus-lost counter counter-measure counter-scripted counter-restart counter-forced measure-present state-save menu-save menu-quit state-load state-load-clock state-refused state-renderer state-path state-behind state-behind-menu state-behind-quit state-start state-start-bad state-load-busy state-load-input state-stale-chord state-load-exit3 state-load-bad-renderer state-load-after-stop state-load-after-end-none gyro gyro-none gyro-options gyro-bounds gyro-stop-busy gyro-race packaged shared-save imported import-stop"
TA_PAR=""
for c in $TA_ALL; do case " $TA_SERIAL " in *" $c "*) ;; *) TA_PAR="$TA_PAR $c" ;; esac; done
# shellcheck disable=SC2086
printf '%s\n' $TA_PAR | xargs -P "${APP_JOBS:-$(($(nproc) * 2))}" -I{} sh tests/app/run-case.sh {} "$TA"
# A timing case that fails is run once more, alone again: the host may be loaded by something outside
# this gate (another worktree's build, a device run); a case that fails twice is a failure. The retry
# is named in the output, so a case that needs it often shows.
TA_RETRIED=""
# Round 291: the three cases that measure the display's own pictures and the on-time count stay
# alone; the other timing cases run TA_GROUP (default 4) at a time, and one that fails in the group
# runs again alone, as before.
TA_ALONE="measure-pictures measure-display measure-ontime"
TA_GROUPED=""
for c in $TA_SERIAL; do case " $TA_ALONE " in *" $c "*) ;; *) TA_GROUPED="$TA_GROUPED $c" ;; esac; done
for c in $TA_ALONE; do
  sh tests/app/run-case.sh "$c" "$TA"
  if [ "$(cat "$TA/$c.rc")" != 0 ] || [ "$(tail -n 1 "$TA/$c.txt")" != "PASS $c" ]; then
    cp "$TA/$c.txt" "$TA/$c.first.txt"
    TA_RETRIED="$TA_RETRIED $c"
    sh tests/app/run-case.sh "$c" "$TA"
  fi
done
# shellcheck disable=SC2086
printf '%s\n' $TA_GROUPED | xargs -P "${TA_GROUP:-4}" -I{} sh tests/app/run-case.sh {} "$TA"
for c in $TA_GROUPED; do
  if [ "$(cat "$TA/$c.rc")" != 0 ] || [ "$(tail -n 1 "$TA/$c.txt")" != "PASS $c" ]; then
    cp "$TA/$c.txt" "$TA/$c.first.txt"
    TA_RETRIED="$TA_RETRIED $c"
    sh tests/app/run-case.sh "$c" "$TA"
  fi
done
[ -z "$TA_RETRIED" ] || echo "note: timing cases run a second time after a first failure (host load?):$TA_RETRIED"
for c in $TA_ALL; do
  if [ "$(cat "$TA/$c.rc" 2>/dev/null)" = 0 ] && [ "$(tail -n 1 "$TA/$c.txt")" = "PASS $c" ]; then nta=$((nta + 1)); else bta="$bta $c"; fi
done
if [ -z "$bta" ]; then
  echo "ok:   the app's run on the host: a normal run, --ei lever's bits above 0 but 4 passed on as the guest's --lever, bit 0 the renderer's and bit 4 too with bit 3 (0: not at all), a guest that exits at once, the 64-bit guest started only where the kernel does not know the 32-bit one's format (guest_pick.h), five start-up failures that stop the sink, a guest gone quiet ended by SIGTERM (SIGKILL 500 ms later when it ignores that), a slow one not, a second run, the activity's end, a pause and resume (also during the wait, the stop, the start), a newer activity's run taking over, no surfaceless EGL, a GL context lacking what the renderer needs (glcompat::prepare), the window surfaces' 8-bit EGL config (8/8/8/0, also as the list's first, else 8/8/8/8, else the run ends at its start), no guest for a run ended in its start, a refused GPU timer query turned off, only the newest ready frame shown when behind (at least every 4th) and every frame when ahead, the skip rules 0 and 4 case by case and rule 4 in a run (only a changed picture, also behind and after a pause; a rule out of range or removed refused; the intervals between new pictures counted, also by the display's present times; the sound after a resume step by step and in a run with a sounding guest (the mark back, a second pause in the fill); after a resume no present into a display holding its last two pictures, and the render thread and the guest at nice -16 until the wake ends, or for the whole run with --ei place 1, and with --ei place 2 the render thread alone on core 3 and the guest on cores 0-2, both set on the render thread before the spawn, nothing pinned on a device without cores 0-3 (round 155); new pictures queued two refreshes apart on the display's clock, case by case and in a run, early and late pictures counted, nothing queued without compositor timing or with swap interval 0; the queue margin 4 ms, 11 ms at --ei native 2, case by case and in a run), each screen's new pictures on time against the guest's VBlanks in the MEASURE and every WINDOW line (late, 2+, early, load pauses apart), one LATE line per late picture of a measured run with its receive, publish, due and shown times, the interval's work, queries and run-queue waits, none without --ei profile, each WINDOW line's measured refresh periods and the guest's VBlanks a second (round 153), a route that ends inside the window still printing its numbers, how a run ended told to the player (a guest's STOP FAIL by name, its line in logcat, the save kept; item 126), a log of each run that did not end ok (a STOP, a renderer's stop, a guest gone without a word or quiet) in <files>/logs and named to the player (by its file name when the path does not fit the line), none for an ok run, --ei stop_frame passed on as the guest's --stop-at-frame (0, -1: nothing), a symlinked or file logs folder refused with the end as before, the ship layout (top 640x384 at y=48, bottom 640x480; round 149), with --ei lever 8 (the panel lever, S23) the top on its whole 640x480, and with --ei native 1 the screens at the panels' size drawn 1:1 there, with --ei native 2 the top's 800x480 at the top's place (a first image of another size placed again for the later size) and the bottom 1:1 (any other value: off), without the extras (Main.java: -1) 2x with the top on the whole panel, the top's 2D draws 1:1 and --lever 8 (mask 24, D47), an explicit lever 0 the letterboxed top and native 0 1x (D46), a tap on the 2.0x bottom screen at its pixel and off it no touch, a lifted finger no touch, a tap mapped by present()'s placement on a surface it does not fill, an owner's play recorded (the save before the run, the guest's record and log, guest.log linked to it; the oldest beyond 5 deleted; nothing for a scripted run), L3's marks in app_mark, a focus loss releasing every button, the stick and the clicks (item 146), R3's counter hidden at the start, shown and hidden, about 30 new pictures a second on the fake display, refused in a measurement run, hidden again at the next run's start, shown from the start in a measured run only with --ei counter 1, the present's parts and each screen's repeats of its last picture in the MEASURE present line; per queued picture its GPU completion and compositor times sorted into the first cause of a late one (MEASURE gpu done, compositor; item 109) and where it landed against its refresh, the phase of its presentation time on the display's grid, early ones after late ones and late-early pairs (MEASURE phase, item 111 (a)), none of it without --ei profile; the in-game menu's save, by A and by a second tap, with the top screen's picture in the slot, a chord's without one, its "Quit game" by two taps told to the activity as the player's end, no other end; savestates (item 131): L3+R3 saves both parts into states/quick once per chord, SELECT+L3+R3 ends the guest and starts a new guest, boundary and session from the state with the player's --save-dir (--state-saves live), unrecorded, SELECT kept from the game, input on the new boundary; a save written behind the game: frames go on, a load meanwhile waits for it, a game ended meanwhile finishes it, a guest without the shared memory gets the part as a file; a guest's, the renderer's and a missing state's refusal named and the run going on; --es state starting from a state's frame, a missing or path-named state refused; falsify round 186: a save and a second load during an open load refused by name, input written across the restart, a chord after a run's end not taken by the next, no restart after a taken load ended other than 7, damaged guest and renderer records and mismatched frames refused with play continuing and a later load working; after a player's run has ended (a stop) SELECT+L3+R3 starts a run from the state, a save refused, no state refused, a measured run not waiting; the gyroscope's thread (item 128): both sensors on at their minimum delays with no call failed (a looper that takes fds without a callback only when prepared for it),a turn and the gravity in the boundary's sample with the pad, off while paused, a resume only re-anchoring, nothing left after stop, without a gyroscope a line and the run going on, --ei gyro 0 and a gyrosens out of 1-1000 no sensor (named), gyrosens 50 with gyroinvert half the turn and yaw inverted; falsify round 211: gyrosens 1001 and -1 refused, 1000 taken, stop() joining a sensor thread inside a slow getEvents, the sample's two writers raced (no yaw going back, no press lost, the whole turn last); a packaged game (item 138): no frame limit without --frames, the guest's --romfs the APK spec of sourceDir, a spec of another path or beside a romfs extra refused by name with no guest started; a shared save folder (item 140) of another shape or without the packaged RomFS refused by name, an unusable one ending the start by name, no guest started; an imported game (item 144): the guest's --romfs exactly <files>/game/romfs.bin:0:<size> and its image <files>/game/code.elf, as a game (lever 8), another path, offset, size 0, a .part name, or one beside an image, romfs or packaged RomFS refused by name with no guest, its shared save folder taking the shape check; the player's language passed as the guest's --language, an empty or malformed one not (item 145); the import's stop for its id and earlier ones only ($nta cases, t_app)"
else
  echo "FAIL: t_app:$bta"; for c in $bta; do sed 's/^/      /' "$TA/$c.txt" | tail -n 8; done; fail=1
fi
# ROADMAP item 158 (D59): the same cases in the release build's mode (build/app/t_app_player,
# OOT3D_PLAYER_MODE): a draw that stops is left out, told once per kind, and the run plays on.
TP=$FIX/app-run-player; rm -rf "$TP"; mkdir -p "$TP"
btp=""
for c in left-out pica-stop-frame; do
  set +e
  timeout -s KILL 60 "$BUILD/app/t_app_player" "$c" "$TP" "$BUILD/app/fake_guest" >"$TP/$c.txt" 2>&1; rtp=$?
  set -e
  [ "$rtp" -eq 0 ] && [ "$(tail -n 1 "$TP/$c.txt")" = "PASS $c" ] || btp="$btp $c"
done
if [ -z "$btp" ]; then
  echo "ok:   the player's build (t_app_player): a renderer's draw STOP and the pica_stop_frame hook are left out, each kind told once (its STOP line in logcat, a log in <files>/logs, a note, a line over the game), the run ends ok; the developer build ends FAIL on the same stops (left-out, pica-stop-frame)"
else
  echo "FAIL: t_app_player:$btp"; for c in $btp; do sed 's/^/      /' "$TP/$c.txt" | tail -n 8; done; fail=1
fi

# --- round 151 (ROADMAP item 106): tools/perf-attribute.py reads the app's own lines (round 153:
# the WINDOW lines' refresh periods and the LATE lines too): the
# measure-ontime run's log above (every 20th picture two refreshes late) gives a SLOW verdict with
# no field named as missing, so the tool and app.cpp's line formats cannot drift apart.
sed -n 's/^log: //p' "$TA/measure-ontime.txt" >"$TA/measure-ontime.log"
set +e
python3 tools/perf-attribute.py sword-route-audio "$TA/measure-ontime.log" >"$TA/perf-attribute.txt" 2>&1; rpa=$?
set -e
# Round 160 (item 117): the fake run has no guest.log, so the verdict is the base load's ERROR
# (never a LOAD line), and it is the only thing missing; the app's lines are all read.
if [ "$rpa" -eq 2 ] && tail -n 1 "$TA/perf-attribute.txt" | grep -q "^perf: ERROR sword-route-audio missing the base load's guest.log's MEASURE blocks (item 117)$" &&
   [ "$(grep -c 'missing' "$TA/perf-attribute.txt")" -eq 1 ] &&
   ! grep -q '^perf: LOAD' "$TA/perf-attribute.txt" &&
   grep -q '^attribute: drift [+-][0-9]* ppm, \(slip every [0-9.]* s\|no slip\), [0-9]* slips predicted in the window (guest [0-9.]* VBlanks a second, top display [0-9.]* Hz' "$TA/perf-attribute.txt" &&
   grep -q '^attribute: unknown [0-9]* late pictures against [0-9]* predicted slips$' "$TA/perf-attribute.txt" &&
   grep -q '^attribute: late pictures \([0-9]*\) (LATE lines \1): app ' "$TA/perf-attribute.txt"; then
  echo "ok:   tools/perf-attribute.py reads the app's own WINDOW, MEASURE and LATE lines (a run with late pictures: no app field missing, the base load's ERROR for want of a guest.log, the drift, every late picture classed; round 153)"
else
  echo "FAIL: tools/perf-attribute.py on the app's lines (exit $rpa):"; sed 's/^/      /' "$TA/perf-attribute.txt"; fail=1
fi

area_done app
