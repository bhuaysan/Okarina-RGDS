#!/bin/sh
# tests/guest: the guest process (runtime/guest, runtime/hle) on synthetic programs under qemu-arm.
# Run by tests/run.sh, or alone: sh tests/guest/run.sh
. "$(dirname "$0")/../lib.sh"
PR="$BUILD/pica-replay"  # the guest's recordings replay through it (was set by the pica part)

# The guest loader (runtime/guest, runtime/hle): the 32-bit process that runs the game's
# code natively. It is built with the NDK and exercised under qemu-arm (tools/run-guest.sh).
# Three synthetic assembly programs, no ROM: one that uses every rewritten
# instruction kind and checks the result itself, one that reaches a call with no handler,
# and one whose image carries no stack size.
GUEST_NDK=${ANDROID_NDK:-$HOME/Tools/android-sdk/ndk/27.2.12479018}
if [ -x "$GUEST_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/clang" ] &&
   command -v qemu-arm >/dev/null 2>&1 && unshare -Urpf true 2>/dev/null; then
  # tools/run-guest.sh is the one way to run the loader on a host: it owns the pid
  # namespace and the time limit, so a guest that hangs is killed (exit 137), not waited on.
  if sh tools/build-guest.sh "$FIX/guest" >"$FIX/guest-build.txt" 2>&1 &&
     sh tests/guest/build.sh "$FIX/guest" >>"$FIX/guest-build.txt" 2>&1; then
    echo "ok:   guest loader and its synthetic programs build"
    # The savestate scripts (section "savestates" below) work only in their own STATE_DIR and only
    # read $FIX/guest, which no check of this area writes after the build above. They run here as
    # two background chains, each one script after the other, beside the checks in between, and
    # their section waits for the chains and reads their outputs: one after the other inside the area they
    # were ~70 s of its ~170 s, and the guest area is the fixture stage's floor. Each script starts
    # only while this area still runs (kill -0 $$), so an area stopped early leaves at most one.
    state_pid=""
    if [ -e "$FIX/guest/t_state_kinds.elf" ] && [ -e "$FIX/guest/t_state_memory.elf" ]; then
      st() {  # <output file> <STATE_DIR> <script> <args...>
        o=$1; d=$2; shift 2
        kill -0 $$ 2>/dev/null || return 0
        STATE_DIR="$d" sh "$@" >"$o" 2>&1 </dev/null || true
      }
      # Two chains of about 32 s each (measured alone): state_services and save_kill_syscalls,
      # ~20 s each, head them.
      (
        st "$FIX/state-services.txt" "$FIX/state-services" tests/guest/state_services.sh "$FIX/guest/guest" "$FIX/guest"
        st "$FIX/state.txt" "$FIX/state-test" tests/guest/state.sh "$FIX/guest/guest" 1 "$FIX/guest"
        st "$FIX/state-hostile.txt" "$FIX/state-hostile" tests/guest/state_hostile.sh "$FIX/guest/guest" "$FIX/guest"
        st "$FIX/state-live.txt" "$FIX/state-live" tests/guest/state_live.sh "$FIX/guest/guest" "$FIX/guest"
        st "$FIX/state-fuse.txt" "$FIX/state-fuse" tests/guest/state_fuse.sh "$FIX/guest/guest" "$FIX/guest"
        st "$FIX/save-kill-first.txt" "$FIX/save-kill-first" tests/guest/save_kill_first.sh "$FIX/guest/guest" "$FIX/guest"
        st "$FIX/save-quit.txt" "$FIX/save-quit" tests/guest/save_quit.sh "$FIX/save-quit" "$FIX/guest" "$BUILD/app/t_app"
        st "$FIX/save-order.txt" "$FIX/save-order" tests/guest/save_order.sh "$FIX/guest/guest" "$FIX/guest"
        st "$FIX/save-stop-drain.txt" "$FIX/save-stop-drain" tests/guest/save_stop_drain.sh "$FIX/guest/guest" "$FIX/guest"
      ) &
      state_pid=$!
      (
        st "$FIX/save-kill-syscalls.txt" "$FIX/save-kill-syscalls" tests/guest/save_kill_syscalls.sh "$FIX/guest/guest" "$FIX/guest"
        if [ -x "$BUILD/pica-live" ] && [ -x "$BUILD/pica-replay" ] && [ -e "$FIX/guest/f_boundary_draw.elf" ]; then
          st "$FIX/state-frames.txt" "$FIX/state-frames" tests/guest/state_frames.sh "$FIX/guest/guest" "$FIX/guest" "$BUILD"
          st "$FIX/state-behind.txt" "$FIX/state-behind" tests/guest/state_behind.sh "$FIX/guest/guest" "$FIX/guest" "$BUILD"
        fi
        st "$FIX/save-kill.txt" "$FIX/save-kill" tests/guest/save_kill.sh "$FIX/guest/guest" "$FIX/guest"
        st "$FIX/save-lock.txt" "$FIX/save-lock" tests/guest/save_lock.sh "$FIX/guest/guest" "$FIX/guest"
        st "$FIX/save-helper.txt" "$FIX/save-helper" tests/guest/save_helper.sh "$FIX/guest/guest" "$FIX/guest"
      ) &
      state_pid="$state_pid $!"
    fi
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" >"$FIX/guest-smoke.txt" 2>&1; g1=$?
    sh tools/run-guest.sh "$FIX/guest/stop.elf" 30 "$FIX/guest/guest" >"$FIX/guest-stop.txt" 2>&1; g2=$?
    sh tools/run-guest.sh "$FIX/guest/smoke-nostack.elf" 30 "$FIX/guest/guest" >"$FIX/guest-nostack.txt" 2>&1; g3=$?
    set -e
    # Every rewritten kind is counted, and the 0.5f literal is counted as left alone.
    if [ "$g1" -eq 0 ] &&
       grep -q '^guest: patch svc=7 tls=3 barrier=2 cond_svc_like=1 ' "$FIX/guest-smoke.txt" &&
       [ "$(grep -c '^debug: smoke: cond$' "$FIX/guest-smoke.txt")" -eq 1 ] &&
       grep -q '^debug: smoke: ok$' "$FIX/guest-smoke.txt" &&
       grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-smoke.txt" &&
       ! grep -q 'FAIL' "$FIX/guest-smoke.txt"; then
      echo "ok:   guest runs the synthetic program: every rewritten kind behaves like the original"
    else
      echo "FAIL: guest smoke run (exit $g1):"; cat "$FIX/guest-smoke.txt"; fail=1
    fi
    if [ "$g2" -eq 3 ] &&
       grep -q '^guest: STOP unimplemented svc 0x02 QueryMemory at site 0x00100000$' "$FIX/guest-stop.txt" &&
       ! grep -q 'EXIT' "$FIX/guest-stop.txt"; then
      echo "ok:   guest stops at a service call with no handler and names it"
    else
      echo "FAIL: guest did not stop at the unimplemented call (exit $g2):"; cat "$FIX/guest-stop.txt"; fail=1
    fi
    if [ "$g3" -eq 2 ] && grep -q '^guest: FAIL load: no usable PT_GNU_STACK' "$FIX/guest-nostack.txt" &&
       ! grep -q 'enter' "$FIX/guest-nostack.txt"; then
      echo "ok:   guest refuses an image that does not state its stack size"
    else
      echo "FAIL: guest accepted an image with no stack size (exit $g3):"; cat "$FIX/guest-nostack.txt"; fail=1
    fi
    # --romfs (docs/overnight/028-romfs-open.md): every C program below gets the synthetic RomFS
    # file from tests/guest/build.sh. Without the option the game's RomFS open stops by name, and
    # a range that does not lie inside its file is refused before the program starts.
    ROMFS="$FIX/guest/romfs.bin:0x1000:0x1800"
    set +e
    sh tools/run-guest.sh "$FIX/guest/t_fs_open.elf" 30 "$FIX/guest/guest" >"$FIX/guest-noromfs.txt" 2>&1; g4=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x2001" >"$FIX/guest-badromfs.txt" 2>&1; g5=$?
    set -e
    if [ "$g4" -eq 3 ] && grep -q '^guest: STOP OpenFileDirectly RomFS: no --romfs was given$' "$FIX/guest-noromfs.txt" &&
       ! grep -q '^debug: PASS' "$FIX/guest-noromfs.txt"; then
      echo "ok:   guest stops at the RomFS open when no --romfs was given"
    else
      echo "FAIL: guest without --romfs did not stop at the RomFS open (exit $g4)"; tail -3 "$FIX/guest-noromfs.txt"; fail=1
    fi
    if [ "$g5" -eq 2 ] && grep -q '^guest: FAIL romfs: the range does not lie inside the file$' "$FIX/guest-badromfs.txt" &&
       ! grep -q '^guest: enter' "$FIX/guest-badromfs.txt"; then
      echo "ok:   guest refuses a --romfs range that is not inside its file"
    else
      echo "FAIL: guest accepted a --romfs range past the end of its file (exit $g5)"; tail -3 "$FIX/guest-badromfs.txt"; fail=1
    fi
    # --save-dir (docs/overnight/052-save-archive-read.md): every C program below gets a fresh,
    # not yet existing save directory under $FIX/save. A line "// save-file: <text>" in its
    # source puts <text> and a line break there as savedata/read.bin first.
    . tests/guest/save_dir.sh  # save_dir <program name> <source> (also used by run-one.sh)
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --save-dir "" >"$FIX/guest-badsave.txt" 2>&1; g6=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --save-dir "$FIX/save/x" --save-dir "$FIX/save/y" >"$FIX/guest-twosave.txt" 2>&1; g7=$?
    set -e
    if [ "$g6" -eq 2 ] && grep -q '^guest: FAIL save-dir: the directory name is empty or too long$' "$FIX/guest-badsave.txt" &&
       [ "$g7" -eq 2 ] && grep -q '^usage: guest <code.elf> \[--romfs' "$FIX/guest-twosave.txt" &&
       ! grep -q '^guest: enter' "$FIX/guest-badsave.txt" "$FIX/guest-twosave.txt"; then
      echo "ok:   guest refuses an empty --save-dir and a second one"
    else
      echo "FAIL: guest accepted a bad --save-dir (exit $g6, $g7)"; tail -n 2 "$FIX/guest-badsave.txt" "$FIX/guest-twosave.txt"; fail=1
    fi
    # --frames <n> (docs/overnight/055-dsp-audio-frame.md): 1 to 999999999, decimal, once. A
    # program that never idles is not ended by it: smoke.elf still exits 0 by ExitProcess.
    fr_ok=1
    for bad in 0 12x "" 1000000000 -1; do
      set +e
      sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --frames "$bad" >"$FIX/guest-badframes.txt" 2>&1; g8=$?
      set -e
      if [ "$g8" -ne 2 ] || ! grep -q '^guest: FAIL frames: not a whole number from 1 to 999999999$' "$FIX/guest-badframes.txt" ||
         grep -q '^guest: enter' "$FIX/guest-badframes.txt"; then
        echo "FAIL: guest accepted --frames '$bad' (exit $g8)"; tail -2 "$FIX/guest-badframes.txt"; fr_ok=0; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --frames 1 --frames 2 >"$FIX/guest-twoframes.txt" 2>&1; g9=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --frames 999999999 >"$FIX/guest-frames-smoke.txt" 2>&1; g10=$?
    set -e
    if [ "$fr_ok" -eq 1 ] && [ "$g9" -eq 2 ] && grep -q '^usage: guest <code.elf> \[--romfs' "$FIX/guest-twoframes.txt" &&
       [ "$g10" -eq 0 ] && grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-frames-smoke.txt" &&
       ! grep -q '^guest: END' "$FIX/guest-frames-smoke.txt"; then
      echo "ok:   guest refuses a bad or second --frames, and a program that never idles still exits by itself"
    else
      echo "FAIL: guest --frames option (exit $g9, $g10)"; tail -n 2 "$FIX/guest-twoframes.txt" "$FIX/guest-frames-smoke.txt"; fail=1
    fi
    # --lever <mask> (runtime/hle/threads.cpp lever_set): decimal digits only, at most 9, once,
    # and only bits that name a lever (bit 29 names none).
    lv_ok=1
    for bad in 12x "" 1000000000 -1 536870912 4294967296; do
      set +e
      sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --lever "$bad" >"$FIX/guest-badlever.txt" 2>&1; g8=$?
      set -e
      case "$bad" in 536870912) want='a bit no lever has' ;; *) want='not a whole number from 0 to 999999999' ;; esac
      if [ "$g8" -ne 2 ] || [ "$(grep -a '^guest: FAIL' "$FIX/guest-badlever.txt")" != "guest: FAIL lever: $want" ] ||
         grep -q '^guest: enter' "$FIX/guest-badlever.txt"; then
        echo "FAIL: guest accepted --lever '$bad' (exit $g8)"; tail -2 "$FIX/guest-badlever.txt"; lv_ok=0; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --lever 0 --lever 0 >"$FIX/guest-twolever.txt" 2>&1; g9=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --lever 0 >"$FIX/guest-lever-smoke.txt" 2>&1; g10=$?
    set -e
    if [ "$lv_ok" -eq 1 ] && [ "$g9" -eq 2 ] && grep -q '^usage: guest <code.elf> \[--romfs' "$FIX/guest-twolever.txt" &&
       [ "$g10" -eq 0 ] && grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-lever-smoke.txt"; then
      echo "ok:   guest refuses a malformed, unnamed-bit or second --lever, and accepts 0"
    else
      echo "FAIL: guest --lever option (exit $g9, $g10)"; tail -n 2 "$FIX/guest-twolever.txt" "$FIX/guest-lever-smoke.txt"; fail=1
    fi
    # kLeverDivider1 (bit 2, runtime/guest/main.cpp divider_patch), kLeverPanel (bit 3,
    # panel_patch) and kLeverInterp (bit 9, interp_patch) change words of a title's code.elf (runtime/guest/title.h): an image whose hash
    # is in no row is refused by name with its hash, and with --title usa (the row named) an image
    # without the row's words is refused by the word check, before it runs. The real program's
    # side is tests/rom/checks/divider-lever*.sh, panel-lever*.sh and title-images.sh.
    lv_ok=1
    for lv in "4:divider 1:the divider's words" "8:panel:the camera's words" "1024:interp:the draw's words"; do
      bit=${lv%%:*} rest=${lv#*:}; what=${rest%%:*} words=${rest#*:}
      set +e
      sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --lever "$bit" >"$FIX/guest-lever-unknown.txt" 2>&1; ga=$?
      sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --lever "$bit" --title usa >"$FIX/guest-lever-words.txt" 2>&1; gb=$?
      set -e
      if [ "$ga" -ne 2 ] || grep -q '^guest: enter' "$FIX/guest-lever-unknown.txt" ||
         ! grep -a '^guest: FAIL' "$FIX/guest-lever-unknown.txt" |
           grep -Eqx "guest: FAIL lever: $what: image 0x[0-9a-f]{16} is not a known title \(runtime/guest/title.cpp\)" ||
         [ "$gb" -ne 2 ] || grep -q '^guest: enter' "$FIX/guest-lever-words.txt" ||
         [ "$(grep -a '^guest: FAIL' "$FIX/guest-lever-words.txt")" != "guest: FAIL lever: $what: $words are not this image's (USA Rev 1's code.elf only)" ]; then
        echo "FAIL: guest --lever $bit on smoke.elf (exit $ga without a row, $gb as usa)"
        tail -n 1 "$FIX/guest-lever-unknown.txt" "$FIX/guest-lever-words.txt"; lv_ok=0; fail=1
      fi
    done
    [ "$lv_ok" -eq 1 ] &&
      echo "ok:   guest refuses --lever 4 (divider 1), 8 (panel) and 1024 (interp) on an image without a title row (its hash named) and, as the USA row, on one without its words"
    # The stub panel_patch's three sites call (falsify item 111 panel): panel.s carries the sites'
    # instruction at their addresses and checks around each that r0-r12, sp, s0-s31, the CPSR and
    # the FPSCR come back intact; it reports what each site stored (5.0 without the lever, 4.0 =
    # 0.8 * 5.0 with it) and that the words beside the store are untouched. panel-eur.elf and
    # panel-jpn.elf carry them at the EUR and JPN rows' sites (title.cpp) and run as those rows; a
    # row whose sites are not the image's is refused.
    pn_ok=1
    for row in usa:panel eur:panel-eur jpn:panel-jpn; do
      t=${row%%:*} elf=${row#*:}
      set +e
      sh tools/run-guest.sh "$FIX/guest/$elf.elf" 30 "$FIX/guest/guest" --title "$t" >"$FIX/guest-panel-plain.txt" 2>&1; g13=$?
      sh tools/run-guest.sh "$FIX/guest/$elf.elf" 30 "$FIX/guest/guest" --title "$t" --lever 8 >"$FIX/guest-panel-lever.txt" 2>&1; g14=$?
      set -e
      if [ "$g13" -eq 0 ] && [ "$g14" -eq 0 ] &&
         [ "$(grep -a '^debug: panel' "$FIX/guest-panel-plain.txt" | tr '\n' ' ')" = "debug: panel: site 0 y debug: panel: site 1 y debug: panel: site 2 y " ] &&
         [ "$(grep -a '^debug: panel' "$FIX/guest-panel-lever.txt" | tr '\n' ' ')" = "debug: panel: site 0 0.8y debug: panel: site 1 0.8y debug: panel: site 2 0.8y " ] &&
         ! grep -q '^guest: lever panel$' "$FIX/guest-panel-plain.txt" && grep -q '^guest: lever panel$' "$FIX/guest-panel-lever.txt"; then
        :
      else
        echo "FAIL: $elf.elf as $t (exit $g13, $g14)"; grep -a -h -e '^debug' -e '^guest: FAIL' "$FIX/guest-panel-plain.txt" "$FIX/guest-panel-lever.txt"; pn_ok=0; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/panel.elf" 30 "$FIX/guest/guest" --title eur --lever 8 >"$FIX/guest-panel-other.txt" 2>&1; g15=$?
    set -e
    if [ "$g15" -ne 2 ] || grep -q '^guest: enter' "$FIX/guest-panel-other.txt" ||
       [ "$(grep -a '^guest: FAIL' "$FIX/guest-panel-other.txt")" != "guest: FAIL lever: panel: the camera's words are not this image's (EUR's code.elf only)" ]; then
      echo "FAIL: panel.elf as eur (exit $g15)"; tail -n 1 "$FIX/guest-panel-other.txt"; pn_ok=0; fail=1
    fi
    [ "$pn_ok" -eq 1 ] &&
      echo "ok:   --lever 8 turns each of its three sites into 0.8 * y at r5 + 20 and keeps r0-r12, sp, s0-s31, the flags and the FPSCR, at the USA, EUR and JPN rows' sites (panel*.elf); USA's sites as EUR refused"
    # --lever 1024 (interp_patch, runtime/hle/interp.cpp): interp.c checks by itself what each picture
    # shows and says how many a step has. The smoke image lacks the draw and must still be refused.
    set +e
    sh tools/run-guest.sh "$FIX/guest/interp.elf" 30 "$FIX/guest/guest" --title usa >"$FIX/guest-interp-plain.txt" 2>&1; gc=$?
    sh tools/run-guest.sh "$FIX/guest/interp.elf" 30 "$FIX/guest/guest" --title usa --lever 1024 >"$FIX/guest-interp-lever.txt" 2>&1; gd=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --title eur --lever 1024 >"$FIX/guest-interp-eur.txt" 2>&1; ge=$?
    set -e
    if [ "$gc" -eq 0 ] && [ "$gd" -eq 0 ] && [ "$ge" -eq 2 ] &&
       [ "$(grep -a '^debug: ' "$FIX/guest-interp-plain.txt" | tr '\n' ' ')" = "debug: interp: one picture a step debug: PASS interp " ] &&
       [ "$(grep -a '^debug: ' "$FIX/guest-interp-lever.txt" | tr '\n' ' ')" = "debug: interp: two pictures a step debug: PASS interp " ] &&
       ! grep -q '^guest: lever interp$' "$FIX/guest-interp-plain.txt" && grep -q '^guest: lever interp$' "$FIX/guest-interp-lever.txt" &&
       [ "$(grep -a '^guest: FAIL' "$FIX/guest-interp-eur.txt")" = "guest: FAIL lever: interp: the draw's words are not this image's (EUR's code.elf only)" ]; then
      echo "ok:   --lever 1024 draws each step twice, first half way from the last one, then as it is; the step's own work once, one picture at a cut (interp.c); smoke.elf refused as EUR"
    else
      echo "FAIL: interp.elf (exit $gc, $gd, as eur $ge)"; grep -a -h -e '^debug' -e '^guest: FAIL' -e '^guest: STOP' "$FIX/guest-interp-plain.txt" "$FIX/guest-interp-lever.txt" "$FIX/guest-interp-eur.txt"; fail=1
    fi
    for t in eur jpn; do
      log="$FIX/guest-interp-$t-enabled.txt"
      if sh tools/run-guest.sh "$FIX/guest/interp-$t.elf" 30 "$FIX/guest/guest" --title "$t" --lever 1024 >"$log" 2>&1 &&
         grep -q '^guest: lever interp$' "$log" &&
         grep -q '^debug: interp: two pictures a step$' "$log" &&
         grep -q '^debug: PASS interp$' "$log"; then
        echo "ok:   $t draws the picture in between at the expected VBlank"
      else
        echo "FAIL: interp-$t.elf"; tail -n 10 "$log"; fail=1
      fi
    done
    # --interp-offer 1 (the app's game run): the hooks placed but the pictures in between off
    # until the app's word says on - without the boundary that is never: one picture a step. As
    # the EUR row smoke.elf runs without them, naming why.
    set +e
    sh tools/run-guest.sh "$FIX/guest/interp.elf" 30 "$FIX/guest/guest" --title usa --interp-offer 1 >"$FIX/guest-interp-offer.txt" 2>&1; go=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --title eur --interp-offer 1 >"$FIX/guest-interp-offer-eur.txt" 2>&1; goe=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --title usa --interp-offer 2 >"$FIX/guest-interp-offer-2.txt" 2>&1; go2=$?
    set -e
    if [ "$go" -eq 0 ] && [ "$goe" -eq 0 ] && [ "$go2" -eq 2 ] &&
       [ "$(grep -a '^debug: ' "$FIX/guest-interp-offer.txt" | tr '\n' ' ')" = "debug: interp: one picture a step debug: PASS interp " ] &&
       grep -q '^guest: interp offered$' "$FIX/guest-interp-offer.txt" &&
       grep -q "^guest: interp not offered: interp: the draw's words are not this image's (EUR's code.elf only)$" "$FIX/guest-interp-offer-eur.txt" &&
       grep -q '^guest: FAIL interp-offer: 2 is not 1$' "$FIX/guest-interp-offer-2.txt"; then
      echo "ok:   --interp-offer 1 places the hooks and draws one picture a step until the app switches them on; smoke.elf as EUR runs without them, named; a value other than 1 refused"
    else
      echo "FAIL: --interp-offer (exit $go, as eur $goe, value 2 $go2)"; grep -a -h -e '^debug' -e '^guest: FAIL' -e '^guest: interp' "$FIX/guest-interp-offer.txt" "$FIX/guest-interp-offer-eur.txt" "$FIX/guest-interp-offer-2.txt"; fail=1
    fi
    # --boots (boots_patch, runtime/hle/boots.cpp): boots.c presses the d-pad and checks what is used.
    bt_ok=1
    for w in "none:boots: none" "33:boots: iron left, hover right" "2:boots: hover left, right off" "0:boots: none"; do
      opt=""; [ "${w%%:*}" = none ] || opt="--boots ${w%%:*}"
      set +e
      # shellcheck disable=SC2086
      sh tools/run-guest.sh "$FIX/guest/boots.elf" 30 "$FIX/guest/guest" --title usa $opt >"$FIX/guest-boots.txt" 2>&1; gb=$?
      set -e
      if [ "$gb" -ne 0 ] || [ "$(grep -a '^debug: ' "$FIX/guest-boots.txt" | tr '\n' ' ')" != "debug: ${w#*:} debug: PASS boots " ]; then
        echo "FAIL: boots.elf ${opt:-without --boots} (exit $gb)"; grep -a -e '^debug' -e '^guest: FAIL' -e '^guest: STOP' "$FIX/guest-boots.txt"; bt_ok=0; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --title eur --boots 33 >"$FIX/guest-boots-eur.txt" 2>&1; gbe=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --title usa --boots 33 >"$FIX/guest-boots-other.txt" 2>&1; gbo=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --title eur --boots 3 >"$FIX/guest-boots-3.txt" 2>&1; gb3=$?
    set -e
    if [ "$bt_ok" -eq 1 ] && [ "$gbe" -eq 0 ] && [ "$gbo" -eq 0 ] && [ "$gb3" -eq 2 ] &&
       grep -q "^guest: boots not offered: boots: the player's item call is not known for EUR$" "$FIX/guest-boots-eur.txt" &&
       grep -q "^guest: boots not offered: boots: the player's words are not this image's" "$FIX/guest-boots-other.txt" &&
       grep -q '^guest: FAIL boots: 3 is not a word' "$FIX/guest-boots-3.txt"; then
      echo "ok:   --boots puts the boots on the d-pad's left and right, not for a child, without them or where the game bars them (boots.c); as EUR or on other words the run goes on without, named; a wrong word refused"
    else
      echo "FAIL: --boots (as eur $gbe, other words $gbo, word 3 $gb3)"; grep -a -h -e '^guest: FAIL' -e '^guest: boots' "$FIX/guest-boots-eur.txt" "$FIX/guest-boots-other.txt" "$FIX/guest-boots-3.txt"; fail=1
    fi
    # The title rows (runtime/guest/title.h): t_poll_yield with its loop at the
    # EUR and JPN rows' poll sites passes as those rows (as the USA row, whose site holds no
    # branch in it, it is refused by name); t_cfg_title answers each row's region and language
    # (USA 1/1, EUR 2/1, JPN 0/0; title.cpp) and, without a row, stops at the region request
    # naming the image's hash; --title refuses a name no row has.
    tt_ok=1
    for row in eur jpn; do
      set +e
      sh tools/run-guest.sh "$FIX/guest/t_poll_yield-$row.elf" 30 "$FIX/guest/guest" --title "$row" --romfs "$ROMFS" --save-dir "$(mktemp -d)" >"$FIX/guest-poll-$row.txt" 2>&1; g16=$?
      set -e
      if [ "$g16" -ne 0 ] || ! grep -aqx 'debug: PASS poll_yield' "$FIX/guest-poll-$row.txt" || grep -aq '^debug: FAIL' "$FIX/guest-poll-$row.txt"; then
        echo "FAIL: t_poll_yield-$row.elf as $row (exit $g16)"; tail -n 2 "$FIX/guest-poll-$row.txt"; tt_ok=0; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/t_poll_yield-eur.elf" 30 "$FIX/guest/guest" --title usa --romfs "$ROMFS" --save-dir "$(mktemp -d)" >"$FIX/guest-poll-other.txt" 2>&1; g17=$?
    set -e
    if [ "$g17" -ne 2 ] || grep -q '^guest: enter' "$FIX/guest-poll-other.txt" ||
       [ "$(grep -a '^guest: FAIL' "$FIX/guest-poll-other.txt")" != "guest: FAIL patch: poll yield: the movie thread's branch is not this image's (USA Rev 1's code.elf only)" ]; then
      echo "FAIL: t_poll_yield-eur.elf as usa (exit $g17)"; tail -n 1 "$FIX/guest-poll-other.txt"; tt_ok=0; fail=1
    fi
    for row in "usa::1:1" "eur::2:1" "jpn::0:0" ":::" "usa:fr:1:2" "usa:es:1:5" "usa:de:1:1" "eur:fr:2:2" "eur:de:2:3" "eur:it:2:4" "eur:es:2:5" "eur:nl:2:1" "jpn:fr:0:0" "usa:en:1:1"; do
      t=${row%%:*} rest=${row#*:}; lang=${rest%%:*} rest=${rest#*:}; region=${rest%%:*} language=${rest#*:}
      set +e
      sh tools/run-guest.sh "$FIX/guest/t_cfg_title.elf" 30 "$FIX/guest/guest" ${t:+--title "$t"} ${lang:+--language "$lang"} --romfs "$ROMFS" --save-dir "$(mktemp -d)" >"$FIX/guest-cfg-title.txt" 2>&1; g18=$?
      set -e
      if [ -n "$t" ]; then
        [ "$g18" -eq 0 ] && grep -aqx 'debug: PASS cfg_title' "$FIX/guest-cfg-title.txt" &&
          [ "$(grep -a '^debug: cfg_title ' "$FIX/guest-cfg-title.txt")" = "debug: cfg_title region $region language $language" ] &&
          [ "$(grep -a '^guest: title ' "$FIX/guest-cfg-title.txt")" = "guest: title $(case $region in 1) echo US ;; 2) echo EUR ;; *) echo JPN ;; esac) language $language" ]
      else
        [ "$g18" -eq 3 ] && ! grep -aq '^debug: cfg_title ' "$FIX/guest-cfg-title.txt" && ! grep -aq '^guest: title ' "$FIX/guest-cfg-title.txt" &&
          grep -a '^guest: STOP' "$FIX/guest-cfg-title.txt" | head -n 1 |
          grep -Eqx 'guest: STOP cfg:u SecureInfoGetRegion: image 0x[0-9a-f]{16} is not a known title \(runtime/guest/title.cpp\)'
      fi || { echo "FAIL: t_cfg_title as '${t:-no row}' (exit $g18)"; grep -a -e '^debug' -e '^guest: STOP' "$FIX/guest-cfg-title.txt" | tail -n 3; tt_ok=0; fail=1; }
    done
    # falsify round 277: the language block asked first (t_cfg_title_language) without a row
    # stops at that request naming the image's hash; t_cfg_title's region request comes first and
    # never reaches the language's own check in ipc_cfg.cpp.
    set +e
    sh tools/run-guest.sh "$FIX/guest/t_cfg_title_language.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(mktemp -d)" >"$FIX/guest-cfg-title-language.txt" 2>&1; g24=$?
    set -e
    if [ "$g24" -ne 3 ] || grep -aq '^debug: cfg_title_language ' "$FIX/guest-cfg-title-language.txt" ||
       ! grep -a '^guest: STOP' "$FIX/guest-cfg-title-language.txt" | head -n 1 |
         grep -Eqx 'guest: STOP cfg:u GetConfigInfoBlk2 language: image 0x[0-9a-f]{16} is not a known title \(runtime/guest/title.cpp\)'; then
      echo "FAIL: t_cfg_title_language without a row (exit $g24)"; grep -a -e '^debug' -e '^guest: STOP' "$FIX/guest-cfg-title-language.txt" | tail -n 3; tt_ok=0; fail=1
    fi
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --title aus >"$FIX/guest-title-bad.txt" 2>&1; g19=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --title usa --title usa >"$FIX/guest-title-two.txt" 2>&1; g20=$?
    set -e
    if [ "$g19" -ne 2 ] || [ "$(grep -a '^guest: FAIL' "$FIX/guest-title-bad.txt")" != "guest: FAIL title: no row is named aus (usa, eur, jpn)" ] ||
       [ "$g20" -ne 2 ] || ! grep -q '^usage: guest <code.elf>' "$FIX/guest-title-two.txt"; then
      echo "FAIL: guest --title aus / twice (exit $g19, $g20)"; tail -n 1 "$FIX/guest-title-bad.txt" "$FIX/guest-title-two.txt"; tt_ok=0; fail=1
    fi
    for bad in EN e "" fr-FR abcdefghi; do
      set +e
      sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --language "$bad" >"$FIX/guest-language-bad.txt" 2>&1; g21=$?
      set -e
      if [ "$g21" -ne 2 ] || grep -q '^guest: enter' "$FIX/guest-language-bad.txt" ||
         [ "$(grep -a '^guest: FAIL' "$FIX/guest-language-bad.txt")" != "guest: FAIL language: $bad is not a language code (2 to 8 letters a-z)" ]; then
        echo "FAIL: guest --language '$bad' (exit $g21)"; tail -n 1 "$FIX/guest-language-bad.txt"; tt_ok=0; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --language abcdefgh >"$FIX/guest-language-8.txt" 2>&1; g22=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --language en --language en >"$FIX/guest-language-two.txt" 2>&1; g23=$?
    set -e
    if [ "$g22" -ne 0 ] || [ "$g23" -ne 2 ] || ! grep -q '^usage: guest <code.elf>' "$FIX/guest-language-two.txt"; then
      echo "FAIL: guest --language abcdefgh / twice (exit $g22, $g23)"; tt_ok=0; fail=1
    fi
    [ "$tt_ok" -eq 1 ] &&
      echo "ok:   the title rows: the poll yield at the EUR and JPN rows' sites (USA's refused there), cfg:u's region and language per row (1/1, 2/1, 0/0) and per --language (USA en/fr/es, EUR en/fr/de/it/es, others English, JPN 0), an image without a row stopped at its region request by hash, an unknown or second --title, a malformed or second --language refused"
    # --input-script (ledger A81): a file that cannot be read, a malformed line (frame 0, a
    # frame that does not rise, an unknown, repeated or missing button, no space) and a script
    # without a line are refused before the game starts; a second one prints the usage line.
    printf '2 A\n2 B\n' >"$FIX/in-norise.txt"; printf '0 A\n' >"$FIX/in-zero.txt"
    printf '3 Z\n' >"$FIX/in-button.txt"; printf '3 A+A\n' >"$FIX/in-twice.txt"
    printf '3 A+\n' >"$FIX/in-plus.txt"; printf '3A\n' >"$FIX/in-space.txt"
    printf '# nothing\n\n' >"$FIX/in-empty.txt"; printf '1 none\n2 A CPAD 1 -1 TOUCH 0 0\n3 none TOUCH 319 239\n4 B CPAD 1 1 GYRO -2147483648 2147483647 0 TOUCH 1 1\n5 none GYRO 7 -7 0\n6 none GYRO 1 1 1 GRAV -32767 32767 0 TOUCH 2 2\n7 A GRAV 0 -512 5\n' >"$FIX/in-ok.txt"
    # Round 085, the circle pad: a value past the page's 156, no y, a word other than CPAD, a
    # second space, a sign without digits.
    printf '3 none CPAD 157 0\n' >"$FIX/in-cpadbig.txt"; printf '3 A CPAD 10\n' >"$FIX/in-cpadone.txt"
    printf '3 A STICK 1 1\n' >"$FIX/in-cpadword.txt"; printf '3 A CPAD 1  1\n' >"$FIX/in-cpadspace.txt"
    printf '3 A CPAD - 1\n' >"$FIX/in-cpadsign.txt"
    # Round 123, the touch screen: x past 319, y past 239, no y, TOUCH before CPAD, a sign, four
    # digits, text after it.
    printf '3 none TOUCH 320 0\n' >"$FIX/in-touchx.txt"; printf '3 none TOUCH 0 240\n' >"$FIX/in-touchy.txt"
    printf '3 A TOUCH 10\n' >"$FIX/in-touchone.txt"; printf '3 A TOUCH 1 1 CPAD 1 1\n' >"$FIX/in-touchorder.txt"
    printf '3 A TOUCH -1 0\n' >"$FIX/in-touchneg.txt"; printf '3 A TOUCH 0001 0\n' >"$FIX/in-touchlong.txt"
    printf '3 A TOUCH 1 1 x\n' >"$FIX/in-touchtail.txt"
    # Round 132, HOME and SLEEP: nothing may follow the word, it is not a button, and it is
    # written in capitals.
    printf '3 HOME A\n' >"$FIX/in-homebutton.txt"; printf '3 A+HOME\n' >"$FIX/in-homeplus.txt"
    printf '3 SLEEP TOUCH 1 1\n' >"$FIX/in-sleeptouch.txt"; printf '3 home\n' >"$FIX/in-homecase.txt"
    # Round 150 (--record-input's lines): " TOUCH up" alone, nothing after it or glued to it; a
    # HOME or SLEEP may share the frame of the line of buttons before it, but not of another
    # event, a line of buttons may not follow an event in its frame, and an event may not go back.
    printf '3 A TOUCH upx\n' >"$FIX/in-touchup.txt"; printf '3 A TOUCH up 1\n' >"$FIX/in-touchup2.txt"
    printf '3 A\n3 HOME\n3 SLEEP\n' >"$FIX/in-hometwo.txt"; printf '3 HOME\n3 A\n' >"$FIX/in-homeafter.txt"
    printf '3 A\n2 HOME\n' >"$FIX/in-homeback.txt"
    # Round 210, the gyroscope's turn: past a signed 32-bit value either way, two axes, eleven
    # digits, a sign without digits, a '+', a second space, GYRO before CPAD or after TOUCH, after
    # HOME, in small letters.
    printf '3 A GYRO 2147483648 0 0\n' >"$FIX/in-gyrobig.txt"; printf '3 A GYRO 0 -2147483649 0\n' >"$FIX/in-gyrosmall.txt"
    printf '3 A GYRO 1 2\n' >"$FIX/in-gyrotwo.txt"; printf '3 A GYRO 0 0 00000000001\n' >"$FIX/in-gyrolong.txt"
    printf '3 A GYRO - 0 0\n' >"$FIX/in-gyrosign.txt"; printf '3 A GYRO +1 0 0\n' >"$FIX/in-gyroplus.txt"
    printf '3 A GYRO 1  1 1\n' >"$FIX/in-gyrospace.txt"; printf '3 A GYRO 1 1 1 CPAD 1 1\n' >"$FIX/in-gyroorder.txt"
    printf '3 A TOUCH 1 1 GYRO 1 1 1\n' >"$FIX/in-gyroafter.txt"; printf '3 HOME GYRO 1 1 1\n' >"$FIX/in-gyrohome.txt"
    printf '3 A gyro 1 1 1\n' >"$FIX/in-gyrocase.txt"
    # Round 214, the gravity: past +-32767 either way, two axes, six digits, a sign without
    # digits, a '+', GRAV before GYRO or after TOUCH, after HOME.
    printf '3 A GRAV 32768 0 0\n' >"$FIX/in-gravbig.txt"; printf '3 A GRAV 0 -32768 0\n' >"$FIX/in-gravsmall.txt"
    printf '3 A GRAV 1 2\n' >"$FIX/in-gravtwo.txt"; printf '3 A GRAV 0 0 000001\n' >"$FIX/in-gravlong.txt"
    printf '3 A GRAV - 0 0\n' >"$FIX/in-gravsign.txt"; printf '3 A GRAV +1 0 0\n' >"$FIX/in-gravplus.txt"
    printf '3 A GRAV 1 1 1 GYRO 1 1 1\n' >"$FIX/in-gravorder.txt"; printf '3 A TOUCH 1 1 GRAV 1 1 1\n' >"$FIX/in-gravafter.txt"
    printf '3 HOME GRAV 1 1 1\n' >"$FIX/in-gravhome.txt"
    printf '1 A TOUCH up\n4 B TOUCH 1 2\n4 HOME\n6 none\n@ open /a\n+1 A\n+1 SLEEP\n+2 none\n' >"$FIX/in-rec.txt"
    # Round 113, anchors: a relative line before any anchor, an absolute one after one, "+0", an
    # unknown kind, a name without '/', a '/' in an open name, "//" in a RomFS path, a script
    # that ends with an anchor, and a RomFS anchor naming no file of --romfs's image (without
    # --romfs it is accepted: no RomFS read can come, as for every docs/input script below).
    printf '+3 A\n' >"$FIX/in-anrel.txt"; printf '@ open /a\n3 A\n' >"$FIX/in-anabs.txt"
    printf '@ open /a\n+0 A\n' >"$FIX/in-anzero.txt"; printf '@ file /a\n+1 A\n' >"$FIX/in-ankind.txt"
    printf '@ open a\n+1 A\n' >"$FIX/in-anslash.txt"; printf '@ open /a/b\n+1 A\n' >"$FIX/in-andir.txt"
    printf '@ romfs /a//b\n+1 A\n' >"$FIX/in-antwo.txt"; printf '1 A\n@ open /a\n' >"$FIX/in-anend.txt"
    printf '@ romfs /dir/four.bin\n+1 A\n' >"$FIX/in-annone.txt"
    # Round 117 (review 201): a zero-length file (/dir/empty.bin), a RomFS name that is a prefix of
    # a file's (/dir/two of two.bin) and one that a file's name is a prefix of, and "+" lines that
    # do not rise within an anchor.
    printf '@ romfs /dir/empty.bin\n+1 A\n' >"$FIX/in-anempty.txt"
    printf '@ romfs /dir/two\n+1 A\n' >"$FIX/in-anprefix.txt"
    printf '@ romfs /dir/two.bin.x\n+1 A\n' >"$FIX/in-anlong.txt"
    printf '@ open /a\n+5 A\n+3 none\n' >"$FIX/in-annorise.txt"
    # Round 113: the lines are as many as the file holds (no longer 256); round 150: a file of
    # 16 MiB or more is refused (1 MiB before). in-long.txt has 60000 lines in 1.3 MB: past every
    # old limit (256 lines, 16 KB, 1 MiB), as a recording of an owner's play with the stick moving.
    awk 'BEGIN { for (i = 1; i <= 60000; ++i) printf "%d %s CPAD %d -1\n", i, (i % 2 ? "A+B" : "none"), i % 150 }' >"$FIX/in-long.txt"
    head -c 16777216 /dev/zero | tr '\0' '#' >"$FIX/in-huge.txt"
    in_ok=1
    for bad in missing norise zero button twice plus space empty cpadbig cpadone cpadword cpadspace cpadsign touchx touchy touchone touchorder touchneg touchlong touchtail homebutton homeplus sleeptouch homecase touchup touchup2 hometwo homeafter homeback gyrobig gyrosmall gyrotwo gyrolong gyrosign gyroplus gyrospace gyroorder gyroafter gyrohome gyrocase gravbig gravsmall gravtwo gravlong gravsign gravplus gravorder gravafter gravhome huge anrel anabs anzero ankind anslash andir antwo anend annone-tree anempty-tree anprefix-tree anlong-tree annorise; do
      romfs_arg=""
      case $bad in
        missing|huge) want='cannot read the file, or it is not smaller than 16777216 bytes' ;;
        empty|anend) want='the script has no line, or ends with an anchor' ;;
        ankind|anslash|andir|antwo) want='an anchor is not "@ open /<name>" or "@ romfs /<path>"' ;;
        anempty-tree|anprefix-tree|anlong-tree)
          case $bad in anempty-tree) f=/dir/empty.bin ;; anprefix-tree) f=/dir/two ;; *) f=/dir/two.bin.x ;; esac
          want="the RomFS has no file $f with data"
          romfs_arg="$FIX/guest/romfs-tree.bin:$(cat "$FIX/guest/romfs-tree.range")" ;;
        annone-tree) want='the RomFS has no file /dir/four.bin with data'
          romfs_arg="$FIX/guest/romfs-tree.bin:$(cat "$FIX/guest/romfs-tree.range")" ;;
        *) want='a line is not "<frame> <buttons>" with rising frames, or "+<frames> <buttons>" after an anchor' ;;
      esac
      set +e
      if [ -n "$romfs_arg" ]; then
        sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$FIX/in-${bad%-tree}.txt" --romfs "$romfs_arg" >"$FIX/guest-badinput.txt" 2>&1; g11=$?
      else
        sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$FIX/in-$bad.txt" >"$FIX/guest-badinput.txt" 2>&1; g11=$?
      fi
      set -e
      if [ "$g11" -ne 2 ] || [ "$(grep -a '^guest: FAIL' "$FIX/guest-badinput.txt")" != "guest: FAIL input-script: $want" ] ||
         grep -q '^guest: enter' "$FIX/guest-badinput.txt"; then
        echo "FAIL: guest accepted --input-script '$bad' (exit $g11)"; tail -2 "$FIX/guest-badinput.txt"; in_ok=0; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$FIX/in-ok.txt" --input-script "$FIX/in-ok.txt" >"$FIX/guest-twoinput.txt" 2>&1; g12=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$FIX/in-ok.txt" >"$FIX/guest-input-smoke.txt" 2>&1; g13=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$FIX/in-long.txt" >"$FIX/guest-input-long.txt" 2>&1; g13l=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$FIX/in-rec.txt" >"$FIX/guest-input-rec.txt" 2>&1; g13r=$?
    set -e
    if [ "$in_ok" -eq 1 ] && [ "$g12" -eq 2 ] && grep -q '^usage: guest <code.elf> \[--romfs' "$FIX/guest-twoinput.txt" &&
       [ "$g13" -eq 0 ] && grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-input-smoke.txt" &&
       [ "$g13l" -eq 0 ] && grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-input-long.txt" &&
       [ "$g13r" -eq 0 ] && grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-input-rec.txt"; then
      echo "ok:   guest refuses a bad or second --input-script (GYRO's and GRAV's included) and runs with a good one, 60000 lines (1.3 MB) long, and one with a record's TOUCH up and events in a line's frame"
    else
      echo "FAIL: guest --input-script option (exit $g12, $g13, $g13l, $g13r)"; tail -n 2 "$FIX/guest-twoinput.txt" "$FIX/guest-input-smoke.txt" "$FIX/guest-input-long.txt" "$FIX/guest-input-rec.txt"; fail=1
    fi
    # The committed scripts (docs/input/*.input, e.g. new-game.input of round 084): the real
    # program needs the owner's ROM, so here the guest only has to accept each one and run.
    for script in docs/input/*.input; do
      set +e
      sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$script" >"$FIX/guest-docinput.txt" 2>&1; g14=$?
      set -e
      if [ "$g14" -eq 0 ] && grep -q '^guest: EXIT ExitProcess$' "$FIX/guest-docinput.txt"; then
        echo "ok:   guest accepts the input script $script"
      else
        echo "FAIL: guest refused the input script $script (exit $g14)"; tail -n 2 "$FIX/guest-docinput.txt"; fail=1
      fi
    done
    # The programs below (t_, s_, x_, c_, f_) are all run here, at once: GUEST_JOBS at a time
    # (default: nproc; GUEST_JOBS=1 is serial). run-one.sh gives each its own log, exit code and
    # save directory; the loops below judge them in the old order, so the output is unchanged.
    # A program that did not run has no .rc file, and its loop says FAIL.
    rm -f "$FIX"/guest-[tsxcf]_*.rc
    ls tests/guest/[tsxcf]_*.c 2>/dev/null | sed 's|.*/||; s|\.c$||' >"$FIX/guest-jobs.txt"
    export FIX ROMFS
    xargs -P "${GUEST_JOBS:-$(nproc)}" -n 1 sh tests/guest/run-one.sh <"$FIX/guest-jobs.txt" ||
      { echo "FAIL: tests/guest/run-one.sh failed for a program"; fail=1; }
    # The C tests (tests/guest/guest_test.h). Adding tests/guest/t_<name>.c is all it takes:
    # it must end with PASS("<name>"), print no FAIL and reach no STOP.
    for src in tests/guest/t_*.c; do
      [ -e "$src" ] || continue
      tname=$(basename "$src" .c); short=${tname#t_}
      grc=$(cat "$FIX/guest-$tname.rc" 2>/dev/null || echo missing)
      if [ "$grc" -eq 0 ] && grep -q "^debug: PASS $short\$" "$FIX/guest-$tname.txt" &&
         ! grep -q 'FAIL\|STOP' "$FIX/guest-$tname.txt"; then
        echo "ok:   guest test $short"
      else
        echo "FAIL: guest test $short (exit $grc):"; grep -v '^svc ' "$FIX/guest-$tname.txt" | tail -8; fail=1
      fi
    done
    # Round 098: the DSP's mixer. The tones in tests/guest/dsp_mix_tones.h are what
    # tests/guest/dsp_mix.py makes (our own encoder); each t_dsp_mix_* program runs again with
    # --audio-out, its file must be what dsp_mix.py's model of the same frames makes, and its log
    # must be the one of the run without the option. A file that cannot be made is refused.
    if python3 tests/guest/dsp_mix.py header - | cmp -s - tests/guest/dsp_mix_tones.h; then
      echo "ok:   tests/guest/dsp_mix_tones.h is what tests/guest/dsp_mix.py makes"
    else
      echo "FAIL: tests/guest/dsp_mix_tones.h differs from 'python3 tests/guest/dsp_mix.py header -'"; fail=1
    fi
    for tname in t_dsp_mix_pcm t_dsp_mix_adpcm t_dsp_mix_aux t_dsp_mix_aux_master t_dsp_mix_filter t_dsp_mix_filter_edge; do
      rm -f "$FIX/$tname.wav"
      set +e
      sh tools/run-guest.sh "$FIX/guest/$tname.elf" 30 "$FIX/guest/guest" --title usa --romfs "$ROMFS" --save-dir "$(save_dir "$tname" "tests/guest/$tname.c")" --audio-out "$FIX/$tname.wav" >"$FIX/guest-$tname-wav.txt" 2>&1; arc=$?
      python3 tests/guest/dsp_mix.py check "$tname" "$FIX/$tname.wav" >"$FIX/dsp-mix-$tname.txt" 2>&1; mrc=$?
      set -e
      if [ "$arc" -eq 0 ] && [ "$mrc" -eq 0 ] && cmp -s "$FIX/guest-$tname-wav.txt" "$FIX/guest-$tname.txt"; then
        echo "ok:   --audio-out of $tname is the model's mix, and the log is unchanged ($(cat "$FIX/dsp-mix-$tname.txt"))"
      else
        echo "FAIL: --audio-out of $tname (exit $arc, model $mrc):"; cat "$FIX/dsp-mix-$tname.txt"
        cmp "$FIX/guest-$tname-wav.txt" "$FIX/guest-$tname.txt" | head -2; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --audio-out "$FIX/no-such-dir/a.wav" >"$FIX/guest-badwav.txt" 2>&1; g15=$?
    set -e
    if [ "$g15" -eq 2 ] && grep -q '^guest: FAIL audio-out: cannot create the file$' "$FIX/guest-badwav.txt" &&
       ! grep -q '^guest: enter' "$FIX/guest-badwav.txt"; then
      echo "ok:   guest refuses an --audio-out file it cannot create"
    else
      echo "FAIL: guest accepted an --audio-out file it cannot create (exit $g15)"; tail -2 "$FIX/guest-badwav.txt"; fail=1
    fi
    # The first OpenArchive made the archive's directory, and nothing in it (ledger A73).
    if [ -d "$FIX/save/t_fs_save_archive/savedata" ] && [ -z "$(ls -A "$FIX/save/t_fs_save_archive/savedata")" ]; then
      echo "ok:   guest made the empty save archive directory under --save-dir"
    else
      echo "FAIL: guest did not make the save archive directory under --save-dir"; fail=1
    fi
    # t_fs_save_write wrote savedata/new.bin through Write: 0x14DC bytes, byte i (i * 7 + 3) & 0xFF,
    # bytes 0x14D8-0x14DB those of 1-4 (ledger A82).
    if python3 -c '
import sys
d = open(sys.argv[1], "rb").read()
want = bytearray((i * 7 + 3) & 0xFF for i in range(0x14DC))
want[0x14D8:0x14DC] = want[1:5]
sys.exit(0 if d == bytes(want) else 1)' "$FIX/save/t_fs_save_write/savedata/new.bin" 2>/dev/null; then
      echo "ok:   guest wrote the save file the game asked for into --save-dir"
    else
      echo "FAIL: guest did not write savedata/new.bin as t_fs_save_write asked"; fail=1
    fi
    # s_<name>.c: a program that must be STOPPED - it asks for something that has no
    # implementation, and the only correct answer is exit 3 with a STOP line, before any PASS.
    # Round 132: tests/guest/s_<name>.input, if there is one, is passed as --input-script.
    for src in tests/guest/s_*.c; do
      [ -e "$src" ] || continue
      tname=$(basename "$src" .c)
      # The first line, "// expect-stop: <text>", names the reason: <text> must be on the STOP line.
      want=$(sed -n '1s|^// expect-stop: ||p' "$src")
      if [ -z "$want" ]; then
        echo "FAIL: $src has no first-line '// expect-stop: <text>' comment"; fail=1; continue
      fi
      grc=$(cat "$FIX/guest-$tname.rc" 2>/dev/null || echo missing)
      stopline=$(grep -a '^guest: STOP ' "$FIX/guest-$tname.txt" | head -n 1)
      if [ "$grc" -eq 3 ] && printf '%s\n' "$stopline" | grep -aqF -- "$want" &&
         ! grep -q '^debug: PASS\|^debug: FAIL' "$FIX/guest-$tname.txt"; then
        echo "ok:   guest program $tname is stopped as it must be"
      else
        echo "FAIL: $tname was not stopped for the reason it names (exit $grc):"
        echo "      expected a STOP line containing: $want"
        echo "      actual STOP line:                ${stopline:-<none>}"
        grep -v '^svc ' "$FIX/guest-$tname.txt" | tail -5; fail=1
      fi
    done
    # ...and the programs that must fail, so that a CHECK which cannot fail is noticed.
    for src in tests/guest/x_*.c; do
      [ -e "$src" ] || continue
      tname=$(basename "$src" .c)
      if [ -e "$FIX/guest-$tname.rc" ] && grep -q "^debug: FAIL $tname.c:" "$FIX/guest-$tname.txt" &&
         ! grep -q '^debug: PASS' "$FIX/guest-$tname.txt"; then
        echo "ok:   guest program $tname fails as it must"
      else
        echo "FAIL: $tname did not report a failure:"; tail -5 "$FIX/guest-$tname.txt"; fail=1
      fi
    done
    # c_<name>.c: a program that writes memory the game may only read (VRAM, ledger A76; HID's
    # block, A81), or reads through null (round 239, item 134). The host must kill it (SIGSEGV:
    # exit 139) after its line "debug: VRAM read", before any PASS. Round 239: the kill comes
    # after exactly one named line, "guest: STOP data abort at pc 0x<8 digits> (guest code),
    # address 0x<8 digits>, ..." (svc.cpp on_fatal); a first line "// expect-stop: <text>", if
    # there is one, must be on it too. tests/guest/c_<name>.input, if there is one, is passed as
    # --input-script. No core file: qemu would write one into the working directory.
    abort_re='^guest: STOP data abort at pc 0x[0-9a-f]\{8\} (guest code), address 0x[0-9a-f]\{8\}, lr 0x[0-9a-f]\{8\}, thread slot [0-9]* (SIGSEGV)$'
    for src in tests/guest/c_*.c; do
      [ -e "$src" ] || continue
      tname=$(basename "$src" .c)
      want=$(sed -n '1s|^// expect-stop: ||p' "$src")
      grc=$(cat "$FIX/guest-$tname.rc" 2>/dev/null || echo missing)
      stopline=$(grep -a '^guest: STOP ' "$FIX/guest-$tname.txt" | head -n 1)
      # Falsify round 239: a line "// expect-pc-in: <function>" names the function the faulting
      # instruction is in; the line's pc must lie inside it (tests/guest/pc-in-symbol.py), so a
      # pc that is lr or another guest address is refused.
      pcin=$(sed -n 's|^// expect-pc-in: ||p' "$src" | head -n 1)
      linepc=$(printf '%s\n' "$stopline" | sed -n 's|^guest: STOP data abort at pc 0x\([0-9a-f]\{8\}\) .*|\1|p')
      if [ "$grc" -eq 139 ] && grep -aq '^debug: VRAM read$' "$FIX/guest-$tname.txt" &&
         [ "$(grep -ac '^guest: STOP ' "$FIX/guest-$tname.txt")" -eq 1 ] &&
         printf '%s\n' "$stopline" | grep -aq "$abort_re" &&
         { [ -z "$want" ] || printf '%s\n' "$stopline" | grep -aqF -- "$want"; } &&
         { [ -z "$pcin" ] || python3 -I tests/guest/pc-in-symbol.py "$FIX/guest/$tname.elf" "$pcin" "${linepc:-0}"; } &&
         ! grep -aq '^debug: PASS\|^debug: FAIL' "$FIX/guest-$tname.txt"; then
        echo "ok:   guest program $tname is killed as it must be, after its data abort line"
      else
        echo "FAIL: $tname was not killed by a named data abort (exit $grc):"
        echo "      expected a STOP line containing: ${want:-data abort ... (guest code)}"
        echo "      actual STOP line:                ${stopline:-<none>}"
        tail -5 "$FIX/guest-$tname.txt"; fail=1
      fi
    done
    # f_<name>.c: a program that never ends by itself. Its first line "// frames: <n>" is passed
    # as --frames <n>, and tests/guest/f_<name>.input, if there is one, as --input-script; it
    # must print "debug: PASS <name>" and be ended with exit 4 and "guest: END after <n> frames"
    # as its last guest line, with no FAIL and no STOP.
    for src in tests/guest/f_*.c; do
      [ -e "$src" ] || continue
      tname=$(basename "$src" .c); short=${tname#f_}
      n=$(sed -n '1s|^// frames: \([0-9][0-9]*\)$|\1|p' "$src")
      if [ -z "$n" ]; then
        echo "FAIL: $src has no first-line '// frames: <n>' comment"; fail=1; continue
      fi
      # (Round 113: a second line "// romfs: tree" gives the program a RomFS with a directory
      # tree: run-one.sh passes it tests/guest/romfs_tree.py's image.)
      grc=$(cat "$FIX/guest-$tname.rc" 2>/dev/null || echo missing)
      last=$(grep -a '^guest: ' "$FIX/guest-$tname.txt" | tail -n 1)
      if [ "$grc" -eq 4 ] && [ "$last" = "guest: END after $n frames" ] &&
         grep -aq "^debug: PASS $short\$" "$FIX/guest-$tname.txt" &&
         ! grep -aq 'FAIL\|STOP' "$FIX/guest-$tname.txt"; then
        echo "ok:   guest program $tname runs until --frames ends it"
      else
        echo "FAIL: $tname was not ended by --frames $n (exit $grc):"; grep -av '^svc ' "$FIX/guest-$tname.txt" | tail -5; fail=1
      fi
    done
    # --stop-at-frame N: the STOP comes where --frames N would end the run, at
    # an idle (no service call, so no save write, in flight): the log before it is the --frames
    # run's log before its "dsp:"/END lines, the last guest line is the fixed STOP text, exit 3,
    # and a save directory the program does not write is byte for byte what it was.
    SA=$FIX/stop-at; rm -rf "$SA"; mkdir -p "$SA/save/savedata"
    printf 'kept\n' >"$SA/save/savedata/read.bin"; (cd "$SA/save" && find . -type f -exec sha256sum {} + | sort) >"$SA/before.txt"
    set +e
    sh tools/run-guest.sh "$FIX/guest/f_hid_no_input.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$SA/save" --stop-at-frame 3 >"$SA/stop.txt" 2>&1; sa1=$?
    sh tools/run-guest.sh "$FIX/guest/f_hid_no_input.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$SA/save2" --frames 3 >"$SA/end.txt" 2>&1; sa2=$?
    sh tools/run-guest.sh "$FIX/guest/f_hid_no_input.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$SA/save3" --frames 3 --stop-at-frame 3 >"$SA/both.txt" 2>&1; sa3=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --stop-at-frame 0 >"$SA/bad.txt" 2>&1; sa4=$?
    set -e
    (cd "$SA/save" && find . -type f -exec sha256sum {} + | sort) >"$SA/after.txt"
    grep -av '^guest: STOP' "$SA/stop.txt" >"$SA/stop-head.txt"; grep -av '^dsp: \|^guest: END' "$SA/end.txt" >"$SA/end-head.txt"
    if [ "$sa1" -eq 3 ] && [ "$(grep -a '^guest: ' "$SA/stop.txt" | tail -n 1)" = "guest: STOP forced at frame 3 (test)" ] &&
       [ "$sa2" -eq 4 ] && cmp -s "$SA/stop-head.txt" "$SA/end-head.txt" && cmp -s "$SA/before.txt" "$SA/after.txt" &&
       [ "$sa3" -eq 3 ] && grep -aqx 'guest: STOP forced at frame 3 (test)' "$SA/both.txt" &&
       [ "$sa4" -eq 2 ] && grep -aqx 'guest: FAIL stop-at-frame: not a whole number from 1 to 999999999' "$SA/bad.txt"; then
      echo "ok:   --stop-at-frame 3 stops where --frames 3 ends, exit 3, the save directory unchanged"
    else
      echo "FAIL: --stop-at-frame (exit $sa1, $sa2, $sa3, $sa4)"; tail -n 2 "$SA/stop.txt" "$SA/both.txt" "$SA/bad.txt"; diff "$SA/stop-head.txt" "$SA/end-head.txt" | head -4; fail=1
    fi
    # Falsification of round 214: a savestate of f_hid_accel_gravity saved at frame 2, inside its
    # first GRAV line, loads into a run that still gives that gravity from frame 3 on
    # (ipc_hid.cpp hid_state_load: script_held_gravity), and a script that differs from it only
    # in one GRAV value is refused at the load (script_hash covers a line's gravity).
    GS=$FIX/state-gravity; rm -rf "$GS"; mkdir -p "$GS"
    sed 's/GRAV 100 -200 300/GRAV 100 -200 301/' tests/guest/f_hid_accel_gravity.input >"$GS/other.input"
    set +e
    sh tools/run-guest.sh "$FIX/guest/f_hid_accel_gravity.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir f_hid_accel_gravity tests/guest/f_hid_accel_gravity.c)" --frames 12 --input-script tests/guest/f_hid_accel_gravity.input --state-save-at 2 "$GS/s2" >"$GS/save.txt" 2>&1; gs1=$?
    sh tools/run-guest.sh "$FIX/guest/f_hid_accel_gravity.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir f_hid_accel_gravity tests/guest/f_hid_accel_gravity.c)" --frames 12 --input-script tests/guest/f_hid_accel_gravity.input --state-load "$GS/s2" >"$GS/load.txt" 2>&1; gs2=$?
    sh tools/run-guest.sh "$FIX/guest/f_hid_accel_gravity.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir f_hid_accel_gravity tests/guest/f_hid_accel_gravity.c)" --frames 12 --input-script "$GS/other.input" --state-load "$GS/s2" >"$GS/other.txt" 2>&1; gs3=$?
    set -e
    if [ "$gs1" -eq 4 ] && grep -aq '^guest: STATE saved at frame 2 ' "$GS/save.txt" &&
       [ "$gs2" -eq 4 ] && grep -aqx 'debug: PASS hid_accel_gravity' "$GS/load.txt" && ! grep -aq 'FAIL\|STOP' "$GS/load.txt" &&
       [ "$gs3" -eq 2 ] && grep -aqx 'guest: FAIL state-load: the hid:USER record was saved with another --input-script' "$GS/other.txt"; then
      echo "ok:   a savestate inside a GRAV line keeps its gravity at the load, and a script with another GRAV value is refused (falsify round 214)"
    else
      echo "FAIL: savestate of a GRAV script (save $gs1, load $gs2, other script $gs3):"
      grep -a '^debug: \|^guest: \(STOP\|FAIL\|STATE\)' "$GS/save.txt" "$GS/load.txt" "$GS/other.txt" | tail -n 4; fail=1
    fi
    # Round 113: f_input_anchor sees its two anchors at the frames its own requests name, once each.
    if [ "$(grep -a '^guest: input anchor' "$FIX/guest-f_input_anchor.txt" | tr '\n' '|')" = "guest: input anchor 1 open /anchor.bin at frame 6|guest: input anchor 2 romfs /dir/three.bin at frame 14|guest: input anchor 3 romfs /one.bin at frame 22|" ]; then
      echo "ok:   guest program f_input_anchor names its three anchors at frames 6, 14 and 22"
    else
      echo "FAIL: f_input_anchor's anchor lines:"; grep -a '^guest: input anchor' "$FIX/guest-f_input_anchor.txt"; fail=1
    fi
    # Round 117: an anchor that never comes is named before END (and nothing else is: f_input_anchor
    # above sees all its anchors and prints no such line).
    if [ "$(grep -a '^guest: input anchor' "$FIX/guest-f_input_anchor_miss.txt")" = "guest: input anchor 1 open /never.bin never seen; 1 script lines not held" ] &&
       ! grep -aq 'never seen' "$FIX/guest-f_input_anchor.txt"; then
      echo "ok:   guest program f_input_anchor_miss names the anchor that never came"
    else
      echo "FAIL: f_input_anchor_miss's anchor line:"; grep -a '^guest: input anchor' "$FIX/guest-f_input_anchor_miss.txt"; fail=1
    fi
    # Round 101 (D23, ledger A299-A301): the audio frames on the virtual clock. The line before
    # END counts them: those due before the VBlank pair after the last frame (the formulas in
    # f_dsp_frame.c): 207 for --frames 60, 4094 for --frames 1200.
    for case in "f_dsp_frame|207" "f_dsp_frame_count|4094"; do
      tname=${case%%|*}; want=${case#*|}
      if [ "$(grep -a '^dsp: ' "$FIX/guest-$tname.txt")" = "dsp: $want audio frames" ]; then
        echo "ok:   guest program $tname raises $want audio frames on the virtual clock"
      else
        echo "FAIL: $tname: want 'dsp: $want audio frames', got '$(grep -a '^dsp: ' "$FIX/guest-$tname.txt")'"; fail=1
      fi
    done
    # --capture (docs/pica-capture.md, card 058-a): f_hid_no_input, run above without it, runs
    # twice more with it. Each log is the plain run's plus one line naming the directory, the two
    # recordings are the same bytes: an index of frames 0-4 behind its header. An empty directory
    # name and a second --capture are refused before the program starts.
    rm -rf "$FIX/cap-a" "$FIX/cap-b"
    set +e
    for c in a b; do
      sh tools/run-guest.sh "$FIX/guest/f_hid_no_input.elf" 30 "$FIX/guest/guest" --title usa --romfs "$ROMFS" --save-dir "$(save_dir f_hid_no_input tests/guest/f_hid_no_input.c)" --frames 4 --capture "$FIX/cap-$c" >"$FIX/guest-cap-$c.txt" 2>&1
      echo $? >"$FIX/guest-cap-$c.code"
    done
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --capture "" >"$FIX/guest-cap-empty.txt" 2>&1; ce=$?
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --capture "$FIX/cap-c" --capture "$FIX/cap-d" >"$FIX/guest-cap-two.txt" 2>&1; ct=$?
    set -e
    if [ "$(cat "$FIX/guest-cap-a.code")" -eq 4 ] && [ "$(grep -ac '^guest: capture ' "$FIX/guest-cap-a.txt")" -eq 1 ] &&
       grep -aqx "guest: capture $FIX/cap-a" "$FIX/guest-cap-a.txt" &&
       grep -av '^guest: capture ' "$FIX/guest-cap-a.txt" | cmp -s - "$FIX/guest-f_hid_no_input.txt"; then
      echo "ok:   guest --capture adds one line to the log and changes nothing else"
    else
      echo "FAIL: guest --capture changed the run (exit $(cat "$FIX/guest-cap-a.code")):"; tail -3 "$FIX/guest-cap-a.txt"; fail=1
    fi
    if [ "$(cat "$FIX/guest-cap-b.code")" -eq 4 ] && [ "$(head -c 7 "$FIX/cap-a/capture.bin")" = PICACAP ] &&
       [ "$(wc -c <"$FIX/cap-a/index.bin")" -eq 96 ] &&
       cmp -s "$FIX/cap-a/capture.bin" "$FIX/cap-b/capture.bin" && cmp -s "$FIX/cap-a/index.bin" "$FIX/cap-b/index.bin"; then
      echo "ok:   two captured runs write the same recording of frames 0-4"
    else
      echo "FAIL: the two captured runs of f_hid_no_input differ or are not frames 0-4"; fail=1
    fi
    if [ "$ce" -eq 2 ] && grep -aqx 'guest: FAIL capture: the directory name is empty' "$FIX/guest-cap-empty.txt" &&
       [ "$ct" -eq 2 ] && grep -q '^usage: guest <code.elf> \[--romfs' "$FIX/guest-cap-two.txt" &&
       ! grep -q '^guest: enter' "$FIX/guest-cap-empty.txt" "$FIX/guest-cap-two.txt" && [ ! -e "$FIX/cap-c" ]; then
      echo "ok:   guest refuses an empty --capture and a second one"
    else
      echo "FAIL: guest accepted a bad --capture (exit $ce, $ct)"; tail -n 2 "$FIX/guest-cap-empty.txt" "$FIX/guest-cap-two.txt"; fail=1
    fi
    # Card 058-b: tests/capture-check.py reads a recording by docs/pica-capture.md. f_capture's,
    # taken twice, is the same bytes and holds, field by field, what the program sent; the
    # recording above is well-formed: five frames, each only its framebuffer info.
    rm -rf "$FIX/cap-e" "$FIX/cap-f"
    set +e
    for c in e f; do
      sh tools/run-guest.sh "$FIX/guest/f_capture.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_capture tests/guest/f_capture.c)" --frames 3 --capture "$FIX/cap-$c" >"$FIX/guest-cap-$c.txt" 2>&1
      echo $? >"$FIX/guest-cap-$c.code"
    done
    python3 tests/capture-check.py "$FIX/cap-e" --synthetic >"$FIX/capture-check-e.txt" 2>&1
    python3 tests/capture-check.py "$FIX/cap-a" >"$FIX/capture-check-a.txt" 2>&1
    set -e
    if [ "$(cat "$FIX/guest-cap-e.code")" -eq 4 ] && [ "$(cat "$FIX/guest-cap-f.code")" -eq 4 ] &&
       cmp -s "$FIX/cap-e/capture.bin" "$FIX/cap-f/capture.bin" && cmp -s "$FIX/cap-e/index.bin" "$FIX/cap-f/index.bin" &&
       grep -qx 'CAPTURE CHECK: PASS 4 frames, 25 records' "$FIX/capture-check-e.txt"; then
      echo "ok:   the capture holds what f_capture sent, field by field, the same in two runs"
    else
      echo "FAIL: the capture of f_capture (exit $(cat "$FIX/guest-cap-e.code")):"; cat "$FIX/capture-check-e.txt"; fail=1
    fi
    if grep -qx 'CAPTURE CHECK: PASS 5 frames, 5 records' "$FIX/capture-check-a.txt"; then
      echo "ok:   the capture of a program that draws nothing is five framebuffer-info frames"
    else
      echo "FAIL: the capture of f_hid_no_input:"; cat "$FIX/capture-check-a.txt"; fail=1
    fi
    # Card 060-b: the guest's own recording of f_capture replays: its list (TEXUNIT_CONFIG, then
    # FINALIZE) is processed, its DisplayTransfer is done (card 067-b), and the framebuffer info it
    # loads, the program's made-up words, is the first thing without an implementation.
    set +e
    "$BUILD/pica-replay" replay "$FIX/cap-e" >"$FIX/replay-cap-e.txt" 2>&1; rc=$?
    set -e
    if [ "$rc" -eq 3 ] && [ "$(tail -n 1 "$FIX/replay-cap-e.txt")" = "pica: STOP FBINFO top header 0xFB000000 frame 0" ]; then
      echo "ok:   pica-replay replays f_capture's recording through its DisplayTransfer"
    else
      echo "FAIL: pica-replay on f_capture's recording (exit $rc):"; sed 's/^/      /' "$FIX/replay-cap-e.txt"; fail=1
    fi
    # --- round 065 guest checks (review 136) -------------------------------------------------
    # (1) Review 129: what --capture compares of the linear heap. f_capture_heap (4 pages, run
    # above without --capture by the f_ loop) is captured, and tests/capture-heap-check.py replays
    # the MEMORY records onto a model heap and compares it, at each RequestDMA, with the heap the
    # program held: a last page never compared, blocks compared on their first 16 bytes only and a
    # page fast path on its first 2 KiB only each leave the model wrong.
    rm -rf "$FIX/cap-h"
    set +e
    sh tools/run-guest.sh "$FIX/guest/f_capture_heap.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_capture_heap tests/guest/f_capture_heap.c)" --frames 3 --capture "$FIX/cap-h" >"$FIX/guest-cap-h.txt" 2>&1; ch=$?
    python3 tests/capture-heap-check.py heap "$FIX/cap-h" >"$FIX/capture-heap-h.txt" 2>&1
    set -e
    if [ "$ch" -eq 4 ] && grep -qx 'CAPTURE HEAP: PASS 4 frames, the model equals the guest heap at 3 commands' "$FIX/capture-heap-h.txt"; then
      echo "ok:   the capture rebuilds the guest's linear heap at each command (edge pages, blocks, halves)"
    else
      echo "FAIL: the capture of f_capture_heap (exit $ch):"; cat "$FIX/capture-heap-h.txt"; fail=1
    fi
    # (2) A killed run leaves whole frames: both files are flushed at every frame's end. The
    # program ends by a write the host kills (139), no exit handler runs; the checker cuts
    # capture.bin after the last indexed frame (a kill can fall between the two flushes) and
    # requires at least frames 0-2 to be there and well formed.
    rm -rf "$FIX/cap-k"
    set +e
    (ulimit -c 0; sh tools/run-guest.sh "$FIX/guest/c_capture_kill.elf" 30 "$FIX/guest/guest" --capture "$FIX/cap-k" >"$FIX/guest-cap-k.txt" 2>&1); ck=$?
    python3 tests/capture-heap-check.py killed "$FIX/cap-k" >"$FIX/capture-killed-k.txt" 2>&1
    set -e
    if [ "$ck" -eq 139 ] && grep -aq '^debug: VRAM read$' "$FIX/guest-cap-k.txt" && grep -q '^CAPTURE KILLED: PASS ' "$FIX/capture-killed-k.txt"; then
      echo "ok:   a killed captured run leaves its finished frames whole on disk"
    else
      echo "FAIL: the capture of c_capture_kill (exit $ck):"; cat "$FIX/capture-killed-k.txt"; fail=1
    fi
    # (3) Review 107, M01: --frames 1 on a program that is stuck (the audio frame woke only
    # threads that wait again) must still end in the STOP, not in END: the stop check comes first.
    set +e
    sh tools/run-guest.sh "$FIX/guest/s_dsp_frame_only.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir s_dsp_frame_only_1 tests/guest/s_dsp_frame_only.c)" --frames 1 >"$FIX/guest-dsp-only-1.txt" 2>&1; cd1=$?
    set -e
    if [ "$cd1" -eq 3 ] && grep -aq '^guest: STOP no guest thread can run: every one is waiting, and the last VBlank ran only the threads it woke$' "$FIX/guest-dsp-only-1.txt" &&
       ! grep -aq '^guest: END' "$FIX/guest-dsp-only-1.txt"; then
      echo "ok:   --frames 1 on a stuck program ends in the stop, not in END"
    else
      echo "FAIL: s_dsp_frame_only with --frames 1 (exit $cd1):"; grep -av '^svc ' "$FIX/guest-dsp-only-1.txt" | tail -4; fail=1
    fi
    # --- end of round 065 guest checks -------------------------------------------------------
    # --- the boundary between the guest and the app --------------
    # (1) runtime/shared/boundary.h compiles for the three builds that share it, the guest's
    # (NDK armv7a), the app's (NDK aarch64) and the host's: its static_asserts pin the layout.
    NDKBIN=${ANDROID_NDK:-$HOME/Tools/android-sdk/ndk/27.2.12479018}/toolchains/llvm/prebuilt/linux-x86_64/bin
    nhb=0
    for cxx in "$NDKBIN/armv7a-linux-androideabi34-clang++" "$NDKBIN/aarch64-linux-android34-clang++" c++; do
      printf '#include "boundary.h"\nint main() { return boundary::kFileBytes == 0; }\n' |
        "$cxx" -std=c++20 -Wall -Wextra -Werror -fno-exceptions -fno-rtti -I runtime/shared -x c++ - -c -o /dev/null >/dev/null 2>&1 &&
        nhb=$((nhb + 1))
    done
    if [ "$nhb" -eq 3 ]; then
      echo "ok:   the boundary header compiles for the guest, the app and the host"
    else
      echo "FAIL: the boundary header does not compile for all three builds ($nhb of 3)"; fail=1
    fi
    # (2) f_boundary_draw runs with --capture and --boundary at once under pica-live, the 64-bit
    # reader: every frame the guest publishes is read once, in order, with the bytes the capture
    # recorded for it (live-check.py); no wait on either side ended by its timeout (wait 2000 ms:
    # a lost wake-up would); the guest's END wakes the waiting reader; the reader's images of
    # frames 0, 3 and 6 equal pica-replay's of the capture at tolerance 0 (one renderer, one
    # host), and consecutive frames differ on both screens.
    LV=$FIX/live; rm -rf "$LV"; mkdir -p "$LV"
    set +e
    "$BUILD/pica-live" "$LV/b.bin" "$LV/out" 2000 -- sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_boundary_draw tests/guest/f_boundary_draw.c)" --frames 6 --capture "$LV/cap" --boundary "$LV/b.bin" >"$LV/run.txt" 2>&1; lrc=$?
    python3 tests/boundary/live-check.py "$LV/cap" "$LV/out/frames.txt" >"$LV/check.txt" 2>&1
    nli=0
    for k in 0 3 6; do
      "$PR" replay "$LV/cap" "$k" "$LV/want-top-$k.png" "$LV/want-bottom-$k.png" >/dev/null 2>&1 &&
        "$PR" compare "$LV/want-top-$k.png" "$LV/out/top-$k.png" 0 >/dev/null 2>&1 &&
        "$PR" compare "$LV/want-bottom-$k.png" "$LV/out/bottom-$k.png" 0 >/dev/null 2>&1 && nli=$((nli + 1))
    done
    "$PR" compare "$LV/out/top-2.png" "$LV/out/top-3.png" 0 >/dev/null 2>&1; d1=$?
    "$PR" compare "$LV/out/bottom-2.png" "$LV/out/bottom-3.png" 0 >/dev/null 2>&1; d2=$?
    set -e
    if [ "$lrc" -eq 0 ] && grep -qx 'LIVE CHECK: PASS 7 frames' "$LV/check.txt" &&
       grep -qx 'pica-live: 7 frames, timeouts guest 0 app 0, audio timeouts 0 dropped 0, run_state 2 exit_code 4' "$LV/run.txt" &&
       grep -qx 'pica-live: command exit 4' "$LV/run.txt" &&
       [ "$(grep -a '^guest: ' "$LV/run.txt" | tail -n 1)" = "guest: END after 6 frames" ] &&
       [ "$nli" -eq 3 ] && [ "$d1" -eq 1 ] && [ "$d2" -eq 1 ]; then
      echo "ok:   every frame crosses the boundary once, in order, and renders as pica-replay renders it"
    else
      echo "FAIL: f_boundary_draw through the boundary (exit $lrc, $nli of 3 images, differ $d1 $d2):"
      cat "$LV/check.txt"; grep -a '^pica-live\|^guest: ' "$LV/run.txt" | tail -n 4; fail=1
    fi
    # Round 121: with --boundary the per-call svc lines are kept in memory and only the last 64
    # are written, after the END line, under their header (runtime/hle/svc.cpp).
    svc_before=$(sed -n '/^guest: END after 6 frames$/q;p' "$LV/run.txt" | grep -ac '^svc 0x' || true)
    svc_after=$(sed -n '/^svc: the last 64 of [0-9]* calls (kept in memory with --boundary):$/,$p' "$LV/run.txt" | grep -ac '^svc 0x' || true)
    if [ "$svc_before" -eq 0 ] && [ "$svc_after" -eq 64 ]; then
      echo "ok:   with --boundary no svc line is written per call; the last 64 follow the END line"
    else
      echo "FAIL: --boundary's svc lines: $svc_before before the END line (want 0), $svc_after under the header (want 64)"; fail=1
    fi
    # Falsify round 121: the 64 kept are the last 64, in order - the same lines a host run of the
    # same program (no --boundary) writes last before its END; and a STOP with --boundary is
    # followed by the ring too, whose last line is the call that stopped.
    rm -rf "$LV/h"; mkdir -p "$LV/h"
    set +e
    sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$LV/h" --frames 6 >"$LV/host.txt" 2>&1; hrc=$?
    "$BUILD/pica-live" "$LV/s.bin" "$LV/sout" 2000 -- sh tools/run-guest.sh "$FIX/guest/stop.elf" 30 "$FIX/guest/guest" --boundary "$LV/s.bin" >"$LV/stop.txt" 2>&1; src=$?
    set -e
    grep -a '^svc 0x' "$LV/host.txt" | tail -n 64 >"$LV/host64.txt"
    sed -n '/^svc: the last 64 of [0-9]* calls (kept in memory with --boundary):$/,$p' "$LV/run.txt" | grep -a '^svc 0x' >"$LV/ring64.txt"
    if [ "$hrc" -eq 4 ] && [ "$(wc -l <"$LV/host64.txt")" -eq 64 ] && cmp -s "$LV/host64.txt" "$LV/ring64.txt"; then
      echo "ok:   --boundary's 64 kept svc lines are the host run's last 64, in order"
    else
      echo "FAIL: --boundary's kept svc lines are not the host run's last 64 (host exit $hrc)"; diff "$LV/host64.txt" "$LV/ring64.txt" | head -4; fail=1
    fi
    if [ "$src" -eq 0 ] && grep -qx 'pica-live: command exit 3' "$LV/stop.txt" &&
       [ "$(grep -a '^guest: STOP\|^svc' "$LV/stop.txt" | tr '\n' '|')" = "guest: STOP unimplemented svc 0x02 QueryMemory at site 0x00100000|svc: the last 1 of 1 calls (kept in memory with --boundary):|svc 0x02 QueryMemory r0=00000000 r1=00000000 r2=00000000 r3=00000000 r4=00000000 lr=01000000 site=00100000|" ]; then
      echo "ok:   a STOP with --boundary is followed by the kept svc lines, the stopping call last"
    else
      echo "FAIL: a STOP with --boundary did not write its kept svc lines after the STOP line (exit $src)"; grep -a '^guest: STOP\|^svc\|^pica-live' "$LV/stop.txt" | head -5; fail=1
    fi
    # Round 124: the kept lines also reach the log when no atexit handler runs (svc.cpp on_fatal,
    # svc_kept_flush). ring <log>: the svc lines under the header.
    ring() { sed -n '/^svc: the last [0-9]* of [0-9]* calls (kept in memory with --boundary):$/,$p' "$1" | grep -a '^svc 0x' || true; }
    # (a) A fault: c_vram_write's write to VRAM under --boundary (and so under the capture's write
    # tracking, which hands the fault on) still ends with SIGSEGV (139), and after its last line
    # the ring holds its one call, the same line as the host run without --boundary printed.
    set +e
    "$BUILD/pica-live" "$LV/f.bin" "$LV/fault" 300 -- sh tools/run-guest.sh "$FIX/guest/c_vram_write.elf" 30 "$FIX/guest/guest" --boundary "$LV/f.bin" >"$LV/fault.txt" 2>&1
    set -e
    if grep -qx 'pica-live: command exit 139' "$LV/fault.txt" &&
       [ "$(grep -a '^debug: \|^svc' "$LV/fault.txt" | sed 's/^\(svc 0x..\) .*/\1/' | tr '\n' '|')" = "debug: VRAM read|svc: the last 1 of 1 calls (kept in memory with --boundary):|svc 0x3d|" ] &&
       [ "$(ring "$LV/fault.txt")" = "$(grep -a '^svc 0x' "$FIX/guest-c_vram_write.txt")" ] &&
       grep -a '^guest: STOP \|^svc: the last ' "$LV/fault.txt" | head -n 1 |
         grep -aq '^guest: STOP data abort at pc 0x[0-9a-f]\{8\} (guest code), address 0x1f000400, '; then
      # Falsify round 239: the data abort line comes first, then the kept svc lines (C3).
      echo "ok:   a guest that dies by SIGSEGV with --boundary writes its kept svc lines first (exit 139 kept)"
    else
      echo "FAIL: a SIGSEGV with --boundary did not write the kept svc lines:"; grep -a '^debug\|^svc\|^pica-live\|^guest' "$LV/fault.txt" | tail -5; fail=1
    fi
    # (b) The _exit path: the recording cannot be written (a file-size limit, SIGXFSZ ignored, so
    # the write fails with EFBIG; the log goes through a pipe outside the limit), the capture's
    # fail() ends with _exit(2), and the ring follows its FAIL line: the host run's calls at the
    # positions the header names.
    rm -rf "$LV/x" "$LV/xcap" "$LV/x.rc"; mkdir -p "$LV/xs"
    set +e
    "$BUILD/pica-live" "$LV/x.bin" "$LV/x" 300 -- sh -c '(trap "" XFSZ; ulimit -f 8; sh tools/run-guest.sh "$@"; echo $? >"$0") 2>&1 | cat' "$LV/x.rc" "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$LV/xs" --frames 6 --capture "$LV/xcap" --boundary "$LV/x.bin" >"$LV/x.txt" 2>&1
    set -e
    xh=$(grep -a -A1 '^guest: FAIL capture: cannot write the recording$' "$LV/x.txt" | sed -n 2p)
    xn=$(echo "$xh" | sed -n 's/^svc: the last \([0-9]*\) of \([0-9]*\) calls (kept in memory with --boundary):$/\1/p')
    xm=$(echo "$xh" | sed -n 's/^svc: the last \([0-9]*\) of \([0-9]*\) calls (kept in memory with --boundary):$/\2/p')
    if [ "$(cat "$LV/x.rc" 2>/dev/null)" = 2 ] && [ -n "$xn" ] && [ "$xn" -ge 1 ] &&
       [ "$(ring "$LV/x.txt")" = "$(grep -a '^svc 0x' "$LV/host.txt" | sed -n "$((xm - xn + 1)),${xm}p")" ]; then
      echo "ok:   the capture's _exit(2) with --boundary writes the kept svc lines after its FAIL line"
    else
      echo "FAIL: the capture's _exit with --boundary (exit $(cat "$LV/x.rc" 2>/dev/null), header '$xh'):"; grep -a '^guest\|^svc:\|^pica-live' "$LV/x.txt" | tail -4; fail=1
    fi
    # (c) A sent signal: SIGTERM (what the app could send before its SIGKILL) to a guest running
    # without end ends it with 143, after the ring: a full one, 64 under its header.
    # The reader runs in the background; t.done marks its end, which is waited for too, so that
    # nothing still holds the boundary file's lock when the next test (or run) starts.
    rm -rf "$LV/t" "$LV/t.rc" "$LV/t.txt" "$LV/t.done"; mkdir -p "$LV/ts"
    # Falsify round 124: the boundary file by its absolute path, which pkill below matches, so
    # that the SIGTERM reaches only this tree's guest, never a concurrent run's in another worktree.
    ALV=$(pwd)/$LV
    # live_ready <tag>: waits until pica-live has drawn frame 9 of <tag>'s run (or the run has
    # ended), at most 30 s. f_boundary_draw makes 76 service calls by the end of its frame 5 (host
    # run, --frames 6), so by frame 9 the ring holds 64 whatever the load. A fixed second after
    # "guest: enter" did not: under a loaded host the run could be sent its signal too early.
    live_ready() {
      i=0; while [ ! -e "$LV/$1/bottom-9.png" ] && [ ! -s "$LV/$1.done" ] && [ "$i" -lt 300 ]; do
        sleep 0.1; i=$((i + 1)); done
    }
    ("$BUILD/pica-live" "$ALV/t.bin" "$LV/t" 2000 -- sh -c 'sh tools/run-guest.sh "$@"; echo $? >"$0"' "$LV/t.rc" "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$LV/ts" --frames 999999 --boundary "$ALV/t.bin" >"$LV/t.txt" 2>&1; echo end >"$LV/t.done") &
    live_ready t
    pkill -TERM -f "^qemu-arm .*--boundary $ALV/t.bin" || true
    i=0; while [ ! -s "$LV/t.done" ] && [ "$i" -lt 200 ]; do sleep 0.2; i=$((i + 1)); done
    if [ "$(cat "$LV/t.rc" 2>/dev/null)" = 143 ] &&
       grep -aqx 'svc: the last 64 of [0-9]* calls (kept in memory with --boundary):' "$LV/t.txt" &&
       [ "$(ring "$LV/t.txt" | wc -l)" -eq 64 ]; then
      echo "ok:   a guest ended by SIGTERM with --boundary writes its 64 kept svc lines (exit 143 kept)"
    else
      echo "FAIL: a SIGTERM with --boundary (exit $(cat "$LV/t.rc" 2>/dev/null)):"; grep -a '^guest\|^svc:\|^pica-live' "$LV/t.txt" | tail -4; fail=1
    fi
    # Falsify round 124. endless <tag> [signal to start ignored]: f_boundary_draw under --boundary
    # without end, as in (c); sets epid to its qemu-arm process once its ring is full (live_ready).
    # endless_end <tag>: waits for its reader to end (t.done above). <tag>.rc is the guest's exit.
    endless() {
      rm -rf "$LV/$1" "$LV/$1.rc" "$LV/$1.txt" "$LV/$1.done"; mkdir -p "$LV/$1s"
      # env --default-signal: SIGINT and SIGQUIT at their default, as in a run from a terminal (a
      # background job of sh starts with them ignored, which svc.cpp keeps; (e)).
      (if [ -n "${2:-}" ]; then trap '' "$2"; fi
       env --default-signal=INT,QUIT "$BUILD/pica-live" "$ALV/$1.bin" "$LV/$1" 2000 -- sh -c 'sh tools/run-guest.sh "$@"; echo $? >"$0"' "$LV/$1.rc" "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$LV/$1s" --frames 999999 --boundary "$ALV/$1.bin" >"$LV/$1.txt" 2>&1; echo end >"$LV/$1.done") &
      live_ready "$1"
      epid=$(pgrep -f "^qemu-arm .*--boundary $ALV/$1.bin" | head -n 1 || true)
    }
    endless_end() { i=0; while [ ! -s "$LV/$1.done" ] && [ "$i" -lt 200 ]; do sleep 0.2; i=$((i + 1)); done; }
    # (d) Each fatal signal the handler names that a run can be sent here ends the guest with its
    # own status (128 + n), after the 64 kept lines. SIGINT is in (g); SIGQUIT is not here. SIGABRT
    # is not here: the host's qemu-arm ends by a SIGABRT sent to it without passing it to the program.
    # SIGILL, SIGFPE and SIGSEGV go to the guest's main thread (tgkill; its tid is epid), the others
    # to the process (kill). qemu-arm's own helper thread (call_rcu_thread, not the guest's) leaves
    # exactly those three unblocked (SigBlk in /proc/<pid>/task/<tid>/status, qemu 10.2.2), and one
    # the kernel hands to it crashes qemu-arm in its host signal handler: exit 139, no ring written
    # (qemu-arm's core, backtrace host_signal_handler <- call_rcu_thread). The device has no such
    # thread; the guest's handler treats SI_TKILL as it treats SI_USER (si_code <= 0: raised again).
    for sg in HUP:129 BUS:135 ILL:132 TRAP:133 FPE:136 SEGV:139; do
      s=${sg%:*} want=${sg#*:}
      endless "d$s"
      case $s in
        ILL|FPE|SEGV)
          [ -n "$epid" ] && python3 -I -c 'import ctypes, os, signal, sys
nr = {"x86_64": 234, "aarch64": 131}[os.uname().machine]
sys.exit(ctypes.CDLL(None, use_errno=True).syscall(nr, int(sys.argv[1]), int(sys.argv[1]), signal.Signals["SIG" + sys.argv[2]].value) != 0)' "$epid" "$s" || true ;;
        *) [ -n "$epid" ] && kill -s "$s" "$epid" 2>/dev/null || true ;;
      esac
      endless_end "d$s"
      # Falsify round 239: a sent signal (si_code <= 0) is no data abort and has no such line.
      if [ "$(cat "$LV/d$s.rc" 2>/dev/null)" = "$want" ] &&
         ! grep -aq '^guest: STOP data abort' "$LV/d$s.txt" &&
         grep -aqx 'svc: the last 64 of [0-9]* calls (kept in memory with --boundary):' "$LV/d$s.txt" &&
         [ "$(ring "$LV/d$s.txt" | wc -l)" -eq 64 ]; then
        echo "ok:   a guest sent SIG$s with --boundary writes its 64 kept svc lines (exit $want kept)"
      else
        echo "FAIL: a SIG$s with --boundary (exit $(cat "$LV/d$s.rc" 2>/dev/null), want $want):"; grep -a '^guest\|^svc:\|^pica-live' "$LV/d$s.txt" | tail -4; fail=1
      fi
    done
    # (e) A signal the guest started with ignored stays ignored (svc.cpp installs only over a
    # default action): SIGHUP to it neither ends it nor writes the ring; only the SIGKILL does (137).
    endless eHUP HUP
    [ -n "$epid" ] && kill -s HUP "$epid" 2>/dev/null
    sleep 1.5
    ealive=no; [ -n "$epid" ] && kill -0 "$epid" 2>/dev/null && ealive=yes
    [ -n "$epid" ] && kill -s KILL "$epid" 2>/dev/null
    endless_end eHUP
    if [ "$ealive" = yes ] && [ "$(cat "$LV/eHUP.rc" 2>/dev/null)" = 137 ] &&
       ! grep -aq '^svc: the last' "$LV/eHUP.txt"; then
      echo "ok:   a signal the guest started with ignored stays ignored with --boundary, and writes no kept svc lines"
    else
      echo "FAIL: an ignored SIGHUP with --boundary (alive after it: $ealive, exit $(cat "$LV/eHUP.rc" 2>/dev/null), ring headers $(grep -ac '^svc: the last' "$LV/eHUP.txt"))"; fail=1
    fi
    # (f) SIGTERM to the guest's own second thread (f_boundary_draw's reader, the newest thread
    # of the process; tgkill) ends the run as one to the process does: 143, after the 64 lines.
    endless fT
    ftid=$(ls "/proc/${epid:-none}/task" 2>/dev/null | sort -n | tail -n 1 || true)
    fn=$(ls "/proc/${epid:-none}/task" 2>/dev/null | wc -l || true)
    [ -n "$ftid" ] && python3 -c 'import ctypes, os, sys
nr = {"x86_64": 234, "aarch64": 131}[os.uname().machine]
sys.exit(ctypes.CDLL(None, use_errno=True).syscall(nr, int(sys.argv[1]), int(sys.argv[2]), 15) != 0)' "$epid" "$ftid" || true
    endless_end fT
    if [ "$fn" -ge 3 ] && [ "$ftid" != "$epid" ] && [ "$(cat "$LV/fT.rc" 2>/dev/null)" = 143 ] &&
       [ "$(ring "$LV/fT.txt" | wc -l)" -eq 64 ]; then
      echo "ok:   a SIGTERM to a guest thread other than the main one writes the 64 kept svc lines (exit 143 kept)"
    else
      echo "FAIL: a SIGTERM to the guest's second thread ($fn threads, exit $(cat "$LV/fT.rc" 2>/dev/null)):"; grep -a '^guest\|^svc:\|^pica-live' "$LV/fT.txt" | tail -4; fail=1
    fi
    # (g) Round 131: a signal the kernel sends with a positive si_code (a tty's ^C or hangup is
    # SI_KERNEL; here F_SETSIG's POLL_IN, tests/guest/sigio-send.py, which checks the code on
    # itself first) is no fault: SIGINT, SIGHUP and SIGTERM end the guest within 1 s with their own
    # status (128 + n), after the 64 kept lines. Before, on_fatal took it for a fault and returned:
    # the ring was written and the guest ran on.
    for sg in INT:130 HUP:129 TERM:143; do
      s=${sg%:*} want=${sg#*:}
      endless "g$s"
      galive=none gsent=no
      if [ -n "$epid" ] && python3 -I tests/guest/sigio-send.py "$epid" "$s" >"$LV/g$s.send" 2>&1; then
        gsent=yes; sleep 1
        galive=no; kill -0 "$epid" 2>/dev/null && galive=yes
      fi
      [ "$galive" = yes ] && kill -s KILL "$epid" 2>/dev/null
      endless_end "g$s"
      if [ "$gsent" = yes ] && [ "$galive" = no ] && [ "$(cat "$LV/g$s.rc" 2>/dev/null)" = "$want" ] &&
         [ "$(ring "$LV/g$s.txt" | wc -l)" -eq 64 ]; then
        echo "ok:   a kernel-sent SIG$s (si_code > 0) with --boundary ends the guest within 1 s (exit $want, 64 kept svc lines)"
      else
        echo "FAIL: a kernel-sent SIG$s with --boundary (sent: $gsent, alive 1 s after: $galive, exit $(cat "$LV/g$s.rc" 2>/dev/null), want $want):"; cat "$LV/g$s.send"; grep -a '^guest\|^svc:\|^pica-live' "$LV/g$s.txt" | tail -4; fail=1
      fi
    done
    # (h) Falsify round 239: a real SIGBUS, in host code. The boundary file shrunk to 0 bytes
    # under a running guest: its next access to the mapping faults (SIGBUS, docs/reference
    # mmap(2): "access to a portion of the buffer that does not correspond to the file"), and
    # on_fatal names it "(host code) ... (SIGBUS)" before the signal ends the guest (135).
    # pica-live maps the same file and dies by its own SIGBUS first (no core file: ulimit -c 0);
    # so the guest's exit is waited for, not the reader's.
    rm -rf "$LV/hB" "$LV/hB.rc" "$LV/hB.txt" "$LV/hB.done"; mkdir -p "$LV/hBs"
    (ulimit -c 0; "$BUILD/pica-live" "$ALV/hB.bin" "$LV/hB" 2000 -- sh -c 'sh tools/run-guest.sh "$@"; echo $? >"$0"' "$LV/hB.rc" "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$LV/hBs" --frames 999999 --boundary "$ALV/hB.bin" >"$LV/hB.txt" 2>&1; echo end >"$LV/hB.done") 2>/dev/null &
    live_ready hB
    truncate -s 0 "$ALV/hB.bin"
    i=0; while [ ! -s "$LV/hB.rc" ] && [ "$i" -lt 200 ]; do sleep 0.2; i=$((i + 1)); done
    if [ "$(cat "$LV/hB.rc" 2>/dev/null)" = 135 ] &&
       [ "$(grep -ac '^guest: STOP ' "$LV/hB.txt")" -eq 1 ] &&
       grep -aq '^guest: STOP data abort at pc 0x[0-9a-f]\{8\} (host code), address 0x[0-9a-f]\{8\}, lr 0x[0-9a-f]\{8\}, thread slot -\{0,1\}[0-9]* (SIGBUS)$' "$LV/hB.txt"; then
      echo "ok:   a SIGBUS in host code (the boundary file shrunk under the guest) is named as a data abort (exit 135 kept)"
    else
      echo "FAIL: a SIGBUS from the shrunk boundary file (exit $(cat "$LV/hB.rc" 2>/dev/null), want 135 and one '(host code) ... (SIGBUS)' data abort line):"; grep -a '^guest: STOP\|^pica-live' "$LV/hB.txt" | tail -3; fail=1
      pkill -KILL -f "^qemu-arm .*--boundary $ALV/hB.bin" || true
    fi
    # (3) The app's stop request wakes the guest waiting on a full ring: after 2 frames the reader
    # waits until the guest has published 5 (the ring is full) and waits, then asks; the guest
    # ends with exit 5 and its line, and no wait on either side timed out. Its --capture of the
    # same run replays: frames 0-5 once each (review 178: the stop recorded frame 5 twice).
    set +e
    "$BUILD/pica-live" "$LV/s.bin" "$LV/stop" 2000 --stop-after 2 -- sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_boundary_draw tests/guest/f_boundary_draw.c)" --frames 100 --capture "$LV/stopcap" --boundary "$LV/s.bin" >"$LV/stop.txt" 2>&1; src=$?
    "$PR" replay "$LV/stopcap" >"$LV/stopcap.txt" 2>&1
    set -e
    if [ "$src" -eq 0 ] && grep -aqx 'guest: END the app asked to stop after 5 frames' "$LV/stop.txt" &&
       grep -qx 'pica-live: 2 frames, timeouts guest 0 app 0, audio timeouts 0 dropped 0, run_state 2 exit_code 5' "$LV/stop.txt" &&
       grep -qx 'pica-live: command exit 5' "$LV/stop.txt" &&
       [ "$(tail -n 1 "$LV/stopcap.txt")" = "pica: END after 6 frames" ]; then
      echo "ok:   the app's stop wakes the guest waiting on a full ring, which ends with exit 5"
    else
      echo "FAIL: the stop request through the boundary (exit $src):"; grep -a '^pica-live\|^guest: ' "$LV/stop.txt" | tail -n 4; fail=1
    fi
    # (4) The app dies: the reader exits after 2 frames without a word. The guest fills the ring,
    # its wait times out (300 ms), it finds the app's lock released and ends with exit 6 and its
    # line (boundary.h, "Liveness") instead of waiting for ever.
    rm -f "$LV/gone.rc"
    set +e
    "$BUILD/pica-live" "$LV/g.bin" "$LV/gone" 300 --die-after 2 -- sh -c 'sh tools/run-guest.sh "$@"; echo $? >"$0"' "$LV/gone.rc" "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_boundary_draw tests/guest/f_boundary_draw.c)" --frames 100 --boundary "$LV/g.bin" >"$LV/gone.txt" 2>&1; grc=$?
    i=0; while [ ! -s "$LV/gone.rc" ] && [ "$i" -lt 150 ]; do sleep 0.2; i=$((i + 1)); done
    set -e
    if [ "$grc" -eq 0 ] && [ "$(cat "$LV/gone.rc" 2>/dev/null)" = 6 ] &&
       grep -aqx 'pica-live: dying after 2 frames' "$LV/gone.txt" &&
       grep -aqx 'guest: END the app is gone after 5 frames' "$LV/gone.txt"; then
      echo "ok:   a guest whose app died ends at its next wait's timeout with exit 6"
    else
      echo "FAIL: the guest after the app died (reader exit $grc, guest exit $(cat "$LV/gone.rc" 2>/dev/null)):"; grep -a '^pica-live\|^guest: ' "$LV/gone.txt" | tail -n 4; fail=1
    fi
    # (4b) the app dies before its guest and the next
    # app creates the same boundary file while that guest still waits (3 s here). The next app's
    # create replaces the file instead of shrinking it (boundary.h, create()): the first guest's
    # mapping stays whole and it ends by name with exit 6 at its wait's timeout - not by a SIGBUS
    # (135) - while the next app's guest runs its frames on the new file.
    rm -f "$LV/kA.rc" "$LV/k.bin"; rm -rf "$LV/kAs" "$LV/kBs"; mkdir -p "$LV/kAs" "$LV/kBs"
    set +e
    (ulimit -c 0; "$BUILD/pica-live" "$LV/k.bin" "$LV/kA" 3000 --die-after 2 -- sh -c 'sh tools/run-guest.sh "$@"; echo $? >"$0"' "$LV/kA.rc" "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$LV/kAs" --frames 100 --boundary "$ALV/k.bin" >"$LV/kA.txt" 2>&1); karc=$?
    "$BUILD/pica-live" "$LV/k.bin" "$LV/kB" 1000 -- sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$LV/kBs" --frames 6 --boundary "$ALV/k.bin" >"$LV/kB.txt" 2>&1; kbrc=$?
    i=0; while [ ! -s "$LV/kA.rc" ] && [ "$i" -lt 150 ]; do sleep 0.2; i=$((i + 1)); done
    set -e
    if [ "$karc" -eq 0 ] && [ "$(cat "$LV/kA.rc" 2>/dev/null)" = 6 ] &&
       grep -aq '^guest: END the app is gone after [0-9]* frames$' "$LV/kA.txt" &&
       ! grep -aq '^guest: STOP' "$LV/kA.txt" && [ "$kbrc" -eq 0 ] &&
       grep -qx 'pica-live: 7 frames, timeouts guest 0 app 0, audio timeouts 0 dropped 0, run_state 2 exit_code 4' "$LV/kB.txt"; then
      echo "ok:   the app dead before its guest, the next app's run on the same boundary file: the old guest ends by name (exit 6, no SIGBUS), the new one runs its 7 frames"
    else
      echo "FAIL: the next app's create beside a guest that outlived its app (first app $karc, its guest $(cat "$LV/kA.rc" 2>/dev/null), want 6; next app $kbrc):"; grep -a '^pica-live\|^guest: ' "$LV/kA.txt" "$LV/kB.txt" | tail -n 6; fail=1
      pkill -KILL -f "^qemu-arm .*--boundary $ALV/k.bin" || true
    fi
    # (4c) two guests never work in one --save-dir at once (ipc_fs.cpp,
    # fs_save_lock). A guest that holds the save folder's lock for longer than the 4 s the next
    # one waits: the next one stops by name before its program starts (exit 2); once the first is
    # gone (SIGKILL: its lock goes with it), a guest takes the folder. Then (4b)'s case with one
    # save folder: the guest that outlived its app holds it, the next app's guest waits for it,
    # the first ends by name (exit 6) and the second runs its 7 frames.
    rm -rf "$LV/sl" "$LV/slA.txt" "$LV/slA.rc" "$LV/slB.txt" "$LV/slC.txt"; mkdir -p "$LV/sl"
    (sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 60 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$ALV/sl" --frames 999999 >"$LV/slA.txt" 2>&1; echo $? >"$LV/slA.rc") &
    i=0; while ! grep -aq '^guest: enter' "$LV/slA.txt" 2>/dev/null && [ "$i" -lt 150 ]; do sleep 0.2; i=$((i + 1)); done
    set +e
    sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$ALV/sl" --frames 2 >"$LV/slB.txt" 2>&1; slb=$?
    pkill -KILL -f "^qemu-arm .*--save-dir $ALV/sl --frames 999999" || true
    i=0; while pgrep -f "^qemu-arm .*--save-dir $ALV/sl --frames 999999" >/dev/null && [ "$i" -lt 150 ]; do sleep 0.2; i=$((i + 1)); done
    sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$ALV/sl" --frames 2 >"$LV/slC.txt" 2>&1; slc=$?
    rm -f "$LV/kA.rc" "$LV/k.bin"; rm -rf "$LV/ks"; mkdir -p "$LV/ks"
    (ulimit -c 0; "$BUILD/pica-live" "$LV/k.bin" "$LV/kA" 2000 --die-after 2 -- sh -c 'sh tools/run-guest.sh "$@"; echo $? >"$0"' "$LV/kA.rc" "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$LV/ks" --frames 100 --boundary "$ALV/k.bin" >"$LV/kA.txt" 2>&1); karc=$?
    "$BUILD/pica-live" "$LV/k.bin" "$LV/kB" 1000 -- sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$LV/ks" --frames 6 --boundary "$ALV/k.bin" >"$LV/kB.txt" 2>&1; kbrc=$?
    i=0; while [ ! -s "$LV/kA.rc" ] && [ "$i" -lt 150 ]; do sleep 0.2; i=$((i + 1)); done
    set -e
    if [ "$slb" -eq 2 ] && grep -aqx 'guest: FAIL save-dir: another guest works in --save-dir (its lock stayed held for 4 s)' "$LV/slB.txt" &&
       grep -aqx "guest: FS waiting for another guest's lock on --save-dir" "$LV/slB.txt" &&
       ! grep -aq '^guest: enter' "$LV/slB.txt" && grep -aq '^guest: enter' "$LV/slA.txt" &&
       [ "$slc" -eq 4 ] && ! grep -aq 'waiting for another guest' "$LV/slC.txt"; then
      echo "ok:   a second guest in a save folder another guest holds stops by name after 4 s, before its program (exit 2); after the first is killed the folder is free"
    else
      echo "FAIL: the save folder's lock (second guest $slb, want 2 and its FAIL line; third $slc, want 4):"; grep -a '^guest: ' "$LV/slB.txt" "$LV/slC.txt" | tail -n 4; fail=1
      pkill -KILL -f "^qemu-arm .*--save-dir $ALV/sl " || true
    fi
    if [ "$karc" -eq 0 ] && [ "$(cat "$LV/kA.rc" 2>/dev/null)" = 6 ] &&
       grep -aq '^guest: END the app is gone after [0-9]* frames$' "$LV/kA.txt" && [ "$kbrc" -eq 0 ] &&
       grep -aqx "guest: FS waiting for another guest's lock on --save-dir" "$LV/kB.txt" &&
       grep -q '^pica-live: 7 frames, timeouts guest 0 app [0-9]*, audio timeouts 0 dropped 0, run_state 2 exit_code 4$' "$LV/kB.txt"; then
      echo "ok:   the next app's guest waits for the save folder while the guest that outlived its app holds it (the app's waits time out meanwhile); that one ends by name (exit 6), the next runs its 7 frames"
    else
      echo "FAIL: one save folder, a guest that outlived its app and the next app's guest (first app $karc, its guest $(cat "$LV/kA.rc" 2>/dev/null), want 6; next app $kbrc):"; grep -a '^pica-live\|^guest: ' "$LV/kA.txt" "$LV/kB.txt" | tail -n 6; fail=1
      pkill -KILL -f "^qemu-arm .*--boundary $ALV/k.bin" || true
    fi
    # (5) A boundary file the guest cannot use is refused before the program starts.
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --boundary "$LV/none.bin" >"$LV/refuse.txt" 2>&1; rrc=$?
    set -e
    if [ "$rrc" -eq 2 ] && grep -aqx 'guest: FAIL boundary: cannot open the boundary file' "$LV/refuse.txt" &&
       ! grep -aq '^guest: enter' "$LV/refuse.txt"; then
      echo "ok:   guest refuses a boundary file it cannot open"
    else
      echo "FAIL: guest accepted a missing boundary file (exit $rrc)"; tail -n 2 "$LV/refuse.txt"; fail=1
    fi
    # --- input from the app through the boundary's input block ----
    # tests/guest/b_hid_boundary.c under tests/boundary/t_input (the app's side: it creates the
    # boundary file, writes one input sample and reads the frames). (a) A+START, touched at
    # (123, 201): the PAD section and the touch entry hold them; (b) LEFT+DOWN, not touched: the
    # touch entry is all zero; (c) sample (a) with --input-script SELECT+START: the script wins,
    # the touch section stays zero, the guest prints no input line; (d) a touch at x 320, off the
    # bottom screen: the guest stops by name.
    printf '1 SELECT+START\n' >"$LV/ss.input"
    in_ok=1
    for c in a b c d; do
      case $c in
        a) smp="0x009 0x00C9007B 1"; extra="" ;;
        b) smp="0x0A0 0 0"; extra="" ;;
        c) smp="0x009 0x00C9007B 1"; extra="--input-script $LV/ss.input" ;;
        d) smp="0x009 0x00C90140 1"; extra="" ;;
      esac
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_input" live "$LV/in-$c.bin" $smp -- sh tools/run-guest.sh "$FIX/guest/b_hid_boundary.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir b_hid_boundary tests/guest/b_hid_boundary.c)" --frames 10 --boundary "$LV/in-$c.bin" $extra >"$LV/in-$c.txt" 2>&1; irc=$?
      set -e
      inputs=$(grep -a '^guest: input ' "$LV/in-$c.txt" | tr '\n' '|')
      case $c in
        a) want_exit=4; want_in="guest: input frame 1 pad 0x009 touch down 123 201|" ;;
        b) want_exit=4; want_in="guest: input frame 1 pad 0x0a0 touch up 0 0|" ;;
        c) want_exit=4; want_in="" ;;
        d) want_exit=3; want_in="" ;;
      esac
      if [ "$irc" -ne 0 ] || [ "$inputs" != "$want_in" ] ||
         ! grep -aqx "t_input: command exit $want_exit" "$LV/in-$c.txt"; then
        echo "FAIL: b_hid_boundary sample $c (exit $irc):"; grep -a '^guest: \|^t_input\|^debug' "$LV/in-$c.txt" | tail -n 4; in_ok=0; fail=1
      elif [ "$c" = d ]; then
        [ "$(grep -a '^guest: STOP' "$LV/in-d.txt")" = "guest: STOP boundary input: pad 0x00000009 touch 1 at (320, 201) is not a sample the app writes" ] ||
          { echo "FAIL: b_hid_boundary sample d did not stop by name"; in_ok=0; fail=1; }
      elif ! grep -aqx 'debug: PASS hid_boundary' "$LV/in-$c.txt" || grep -aq 'FAIL\|STOP' "$LV/in-$c.txt" ||
           [ "$(grep -a '^guest: ' "$LV/in-$c.txt" | tail -n 1)" != "guest: END after 10 frames" ]; then
        echo "FAIL: b_hid_boundary sample $c:"; grep -a '^guest: \|^debug' "$LV/in-$c.txt" | tail -n 4; in_ok=0; fail=1
      fi
    done
    if [ "$in_ok" -eq 1 ]; then
      echo "ok:   the app's input sample reaches HID's PAD and touch sections; the script wins; a bad sample stops"
    fi
    # --- round 088 (docs/findings.md, round 082): the other guards of a bad input sample ---------
    # Each sample breaks one rule of the boundary's input block (boundary.h, "Input") and nothing
    # else, so it kills the mutation that drops that one condition of ipc_hid.cpp's stop: (e) a
    # touch at y 240 (x in range); (f) "not down" that still carries a position; (g) pad bit 12;
    # (h) touch_down 2; round 214: (k) a gravity word past +32767, (l) one past -32767.
    in88_ok=1
    for c in e f g h k l; do
      case $c in
        e) smp="0x009 0x00F00010 1"; want_exit=3; want_stop="guest: STOP boundary input: pad 0x00000009 touch 1 at (16, 240) is not a sample the app writes"; want_in="" ;;
        f) smp="0x009 0x00C9007B 0"; want_exit=3; want_stop="guest: STOP boundary input: pad 0x00000009 touch 0 at (123, 201) is not a sample the app writes"; want_in="" ;;
        g) smp="0x1000 0 0"; want_exit=3; want_stop="guest: STOP boundary input: pad 0x00001000 touch 0 at (0, 0) is not a sample the app writes"; want_in="" ;;
        h) smp="0x009 0x00C9007B 2"; want_exit=3; want_stop="guest: STOP boundary input: pad 0x00000009 touch 2 at (123, 201) is not a sample the app writes"; want_in="" ;;
        k) smp="0x009 0 0 grav=0,32768,0"; want_exit=3; want_stop="guest: STOP boundary input: gravity 0 32768 0 is not a sample the app writes"; want_in="" ;;
        l) smp="0x009 0 0 grav=1,2,-32768"; want_exit=3; want_stop="guest: STOP boundary input: gravity 1 2 -32768 is not a sample the app writes"; want_in="" ;;
      esac
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_input" live "$LV/in-$c.bin" $smp -- sh tools/run-guest.sh "$FIX/guest/b_hid_boundary.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir b_hid_boundary tests/guest/b_hid_boundary.c)" --frames 10 --boundary "$LV/in-$c.bin" >"$LV/in-$c.txt" 2>&1; irc=$?
      set -e
      inputs=$(grep -a '^guest: input ' "$LV/in-$c.txt" | tr '\n' '|')
      if [ "$irc" -ne 0 ] || [ "$inputs" != "$want_in" ] || ! grep -aqx "t_input: command exit $want_exit" "$LV/in-$c.txt"; then
        echo "FAIL: b_hid_boundary sample $c (exit $irc):"; grep -a '^guest: \|^t_input\|^debug' "$LV/in-$c.txt" | tail -n 4; in88_ok=0; fail=1
      elif [ "$want_exit" -eq 3 ]; then
        [ "$(grep -a '^guest: STOP' "$LV/in-$c.txt")" = "$want_stop" ] ||
          { echo "FAIL: b_hid_boundary sample $c did not stop by name:"; grep -a '^guest: STOP' "$LV/in-$c.txt"; in88_ok=0; fail=1; }
      elif ! grep -aqx 'debug: PASS hid_boundary' "$LV/in-$c.txt" || grep -aq 'FAIL\|STOP' "$LV/in-$c.txt"; then
        echo "FAIL: b_hid_boundary sample $c:"; grep -a '^guest: \|^debug' "$LV/in-$c.txt" | tail -n 4; in88_ok=0; fail=1
      fi
    done
    if [ "$in88_ok" -eq 1 ]; then
      echo "ok:   each rule of a bad input sample stops by name (y 240, a position while up, pad bit 12, touch_down 2, a gravity word past +-32767)"
    fi
    # --- the app's circle pad and the latch of short presses -------
    # (i) B held, circle pad (-100, 120): the PAD entries hold the pad and its direction bits
    # (b_hid_boundary sample C), the guest logs it once; (j) A written and released before the
    # guest's first read: A is pressed in frame 1 and released in frame 2 (sample D); (k) a circle
    # pad at X 157, past the range: the guest stops by name.
    in96_ok=1
    for c in i j k; do
      case $c in
        i) smp="0x002 0 0 cpad=-100,120"; want_exit=4; want_stop=""; want_in="guest: input frame 1 pad 0x002 touch up 0 0|guest: input frame 1 cpad -100 120|" ;;
        j) smp="0x001 0 0 then=0"; want_exit=4; want_stop=""; want_in="guest: input frame 1 pad 0x001 touch up 0 0|guest: input frame 2 pad 0x000 touch up 0 0|" ;;
        k) smp="0x000 0 0 cpad=157,0"; want_exit=3; want_stop="guest: STOP boundary input: circle pad (157, 0) is not a sample the app writes"; want_in="" ;;
      esac
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_input" live "$LV/in-$c.bin" $smp -- sh tools/run-guest.sh "$FIX/guest/b_hid_boundary.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir b_hid_boundary tests/guest/b_hid_boundary.c)" --frames 10 --boundary "$LV/in-$c.bin" >"$LV/in-$c.txt" 2>&1; irc=$?
      set -e
      inputs=$(grep -a '^guest: input ' "$LV/in-$c.txt" | tr '\n' '|')
      if [ "$irc" -ne 0 ] || [ "$inputs" != "$want_in" ] || ! grep -aqx "t_input: command exit $want_exit" "$LV/in-$c.txt"; then
        echo "FAIL: b_hid_boundary sample $c (exit $irc):"; grep -a '^guest: \|^t_input\|^debug' "$LV/in-$c.txt" | tail -n 4; in96_ok=0; fail=1
      elif [ "$want_exit" -eq 3 ]; then
        [ "$(grep -a '^guest: STOP' "$LV/in-$c.txt")" = "$want_stop" ] ||
          { echo "FAIL: b_hid_boundary sample $c did not stop by name:"; grep -a '^guest: STOP' "$LV/in-$c.txt"; in96_ok=0; fail=1; }
      elif ! grep -aqx 'debug: PASS hid_boundary' "$LV/in-$c.txt" || grep -aq 'FAIL\|STOP' "$LV/in-$c.txt" ||
           [ "$(grep -a '^guest: ' "$LV/in-$c.txt" | tail -n 1)" != "guest: END after 10 frames" ]; then
        echo "FAIL: b_hid_boundary sample $c:"; grep -a '^guest: \|^debug' "$LV/in-$c.txt" | tail -n 4; in96_ok=0; fail=1
      fi
    done
    if [ "$in96_ok" -eq 1 ]; then
      echo "ok:   the app's circle pad reaches the PAD entries; a press released before a frame is seen in it; a pad past the range stops"
    fi
    # --- the app's HOME and SLEEP through the boundary's app_event ---
    # tests/guest/b_apt_boundary.c under t_input live, which writes the events: (home) HOME before
    # the start: held until APT is initialized and its start parameter received, then notified,
    # and the game's way through the Home Menu ends with the wake-up 11; (sleep) SLEEP: 3, 5, 6;
    # (both) HOME then SLEEP before the start: only the newer, SLEEP, is taken; (again) HOME, and
    # HOME again once the app read frame 6, while the program is on its way to the Home Menu:
    # the second is held until the first wake-up is received, then taken. The guest's app/APT
    # lines are compared in order with their frame numbers taken out (a held event's frame
    # depends on when the app wrote it).
    in138_ok=1
    for c in home sleep both again; do
      case $c in
        home) ev="event=home"; want_seq="1 11"
              want_log="app HOME held|app HOME queued|APT notification 1|APT JumpToHomeMenu|" ;;
        sleep) ev="event=sleep"; want_seq="3 5 6"
               want_log="app SLEEP held|app SLEEP queued|APT notification 3|APT the shell opens|" ;;
        both) ev="event=home event=sleep"; want_seq="3 5 6"
              want_log="app SLEEP held|app SLEEP queued|APT notification 3|APT the shell opens|" ;;
        again) ev="event=home later=6:home"; want_seq="1 11 1 11"
               want_log="app HOME held|app HOME queued|APT notification 1|app HOME held|APT JumpToHomeMenu|app HOME queued|APT notification 1|APT JumpToHomeMenu|" ;;
      esac
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_input" live "$LV/ev-$c.bin" 0 0 0 $ev -- sh tools/run-guest.sh "$FIX/guest/b_apt_boundary.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir b_apt_boundary tests/guest/b_apt_boundary.c)" --frames 30 --boundary "$LV/ev-$c.bin" >"$LV/ev-$c.txt" 2>&1; erc=$?
      set -e
      seq=$(sed -n 's/^debug: apt_boundary //p' "$LV/ev-$c.txt")
      log=$(grep -a '^guest: app \|^guest: APT ' "$LV/ev-$c.txt" |
            sed -e 's/^guest: \(app [A-Z]*\) at frame [0-9]* \(held\|queued\).*/\1 \2/' \
                -e 's/^guest: \(APT notification [0-9]*\).*/\1/' -e 's/^guest: \(APT JumpToHomeMenu\).*/\1/' \
                -e 's/^guest: \(APT the shell opens\).*/\1/' | tr '\n' '|')
      if [ "$erc" -ne 0 ] || ! grep -aqx "t_input: command exit 4" "$LV/ev-$c.txt" ||
         ! grep -aqx 'debug: PASS apt_boundary' "$LV/ev-$c.txt" || grep -aq 'FAIL\|STOP' "$LV/ev-$c.txt" ||
         [ "$(grep -a '^guest: ' "$LV/ev-$c.txt" | tail -n 1)" != "guest: END after 30 frames" ] ||
         [ "$seq" != "$want_seq" ] || [ "$log" != "$want_log" ]; then
        echo "FAIL: b_apt_boundary case $c (exit $erc): notifications '$seq' (want '$want_seq'), log '$log' (want '$want_log')"
        grep -a '^guest: STOP\|^debug: FAIL\|^t_input' "$LV/ev-$c.txt" | tail -n 3; in138_ok=0; fail=1
      fi
    done
    if [ "$in138_ok" -eq 1 ]; then
      echo "ok:   the app's HOME and SLEEP reach APT through app_event: held until APT can take them, the newest of several, a second HOME after the first wake-up"
    fi
    # --- --record-input, the app's input as an --input-script -------
    # Under t_input live, which writes samples while the guest runs (at=: once the app has read
    # frame k), the guest records what HID took; the record, given back as --input-script without
    # the boundary, must make the program print the same lines. (touch) tests/guest/b_hid_record.c
    # with a touch, the circle pad and buttons, the touch and the pad each also moved alone (the
    # samples 5 app frames apart, so that the guest, at most a few frames ahead, takes each): its per-frame hashes of HID's PAD and touch
    # sections equal, the record's form as ipc_hid.cpp writes it (a first line with TOUCH, the two
    # OpenFiles of frame 6 as anchors, the third at 30 left out with no line after it, "+" lines,
    # the end comment) and the replay sees both anchors at frame 6; (plain) no touch at all: the
    # first line's " TOUCH up" (without it the touch section is not written and the hashes differ);
    # with two marks (mark=, the app's L3): "guest: input mark <k> at frame <n>" in the log and
    # "# mark <k> at frame <n>" in the record, at the same frames, none in the replay;
    # (home) b_apt_boundary with the app's HOME: the record has the HOME line, the replay gives the
    # same notifications and APT lines; (gyro, round 210) the app's accumulated angles (gyro=, at=):
    # the first sample only gives the angles to take differences to, then a yaw of -256 to 256
    # across the wrap (a turn of 512) and a pitch and roll turn: the guest's log names each turn at
    # its frame and its end at the next, the record holds them as " GYRO" lines, and the replay
    # logs the same turns at the same frames; (grav, round 214) the app's gravity (grav=, at=):
    # given from the first frame, changed, none, given again: the log names where it starts and
    # stops, the record holds the three gravities as " GRAV" lines, and the replay's hashes (which
    # cover the accelerometer section) and gravity lines are the same. --record-input with
    # --input-script is refused.
    rec_ok=1
    RC=$LV/rec; rm -rf "$RC"; mkdir -p "$RC"
    for c in touch plain home gyro grav; do
      case $c in
        touch) prog=b_hid_record; n=40; smp="0x001 0 0 at=2:0x003:0x00640032:1:0,0 at=7:0x003:0x00780032:1:0,0 at=12:0x002:0:0:-100,120 at=17:0x002:0:0:50,-60 at=22:0:0:0:0,0" ;;
        plain) prog=b_hid_record; n=40; smp="0x001 0 0 at=5:0x002:0:0:-100,120 at=11:0x002:0:0:156,-156 at=16:0:0:0:0,0 mark=8 mark=14" ;;
        home) prog=b_apt_boundary; n=30; smp="0 0 0 event=home" ;;
        gyro) prog=b_hid_record; n=40; smp="0x001 0 0 gyro=-256,5,0 at=5:0x001:0:0:0,0:256,5,0 at=11:0x001:0:0:0,0:256,-65531,90 at=16:0:0:0:0,0:256,-65531,90" ;;
        grav) prog=b_hid_record; n=40; smp="0x001 0 0 grav=0,0,512 at=5:0x001:0:0:0,0:0,0,0:0,356,368 at=11:0x001:0:0:0,0:0,0,0:0,0,0 at=16:0:0:0:0,0:0,0,0:-5,-512,7" ;;
      esac
      src=tests/guest/$prog.c
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_input" live "$RC/$c.bin" $smp -- sh tools/run-guest.sh "$FIX/guest/$prog.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir "$prog" "$src")" --frames "$n" --boundary "$RC/$c.bin" --record-input "$RC/$c.input" >"$RC/$c-app.txt" 2>&1; arc=$?
      sh tools/run-guest.sh "$FIX/guest/$prog.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir "$prog" "$src")" --frames "$n" --input-script "$RC/$c.input" >"$RC/$c-rep.txt" 2>&1; rrc=$?
      set -e
      dbg_a=$(grep -a '^debug: ' "$RC/$c-app.txt" | tr '\n' '|'); dbg_r=$(grep -a '^debug: ' "$RC/$c-rep.txt" | tr '\n' '|')
      apt_a=$(grep -a '^guest: APT \|^guest: input frame [0-9]* gyro \|^guest: input frame [0-9]* gravity ' "$RC/$c-app.txt" | tr '\n' '|')
      apt_r=$(grep -a '^guest: APT \|^guest: input frame [0-9]* gyro \|^guest: input frame [0-9]* gravity ' "$RC/$c-rep.txt" | tr '\n' '|')
      form=1
      case $c in
        touch) [ "$(sed -n 2p "$RC/$c.input")" = "1 A TOUCH up" ] || form=0
               [ "$(grep -c '^@ open /rec.bin$' "$RC/$c.input")" -eq 2 ] && grep -q '^+[0-9]* none$' "$RC/$c.input" &&
               grep -q ' A+B TOUCH 50 100$' "$RC/$c.input" && grep -q ' A+B TOUCH 50 120$' "$RC/$c.input" &&
               grep -q ' B CPAD -100 120$' "$RC/$c.input" && grep -q ' B CPAD 50 -60$' "$RC/$c.input" &&
               [ "$(grep -a '^guest: input anchor' "$RC/$c-rep.txt" | tr '\n' '|')" = "guest: input anchor 1 open /rec.bin at frame 6|guest: input anchor 2 open /rec.bin at frame 6|" ] || form=0 ;;
        plain) [ "$(sed -n 2p "$RC/$c.input")" = "1 A TOUCH up" ] && ! grep -q ' TOUCH [0-9]' "$RC/$c.input" || form=0
               # round 150: the two marks (L3), in the log and in the record at the same frames
               marks_log=$(sed -n 's/^guest: input mark \([0-9]*\) at frame \([0-9]*\)$/\1 \2/p' "$RC/$c-app.txt" | tr '\n' '|')
               marks_rec=$(sed -n 's/^# mark \([0-9]*\) at frame \([0-9]*\)$/\1 \2/p' "$RC/$c.input" | tr '\n' '|')
               case $marks_log in "1 "*"|2 "*"|") ;; *) form=0 ;; esac
               [ "$marks_log" = "$marks_rec" ] && ! grep -aq '^guest: input mark' "$RC/$c-rep.txt" || form=0 ;;
        home) grep -q '^[0-9]* HOME$' "$RC/$c.input" && [ "$dbg_a" = "debug: apt_boundary 1 11|debug: PASS apt_boundary|" ] || form=0 ;;
        gyro) turns=$(sed -n 's/^guest: input frame [0-9]* gyro //p' "$RC/$c-app.txt" | tr '\n' '|')
              [ "$turns" = "512 0 0|0 0 0|0 -65536 90|0 0 0|" ] &&
              [ "$(grep -c ' GYRO ' "$RC/$c.input")" -eq 2 ] && grep -q '^+\?[0-9]* A GYRO 512 0 0$' "$RC/$c.input" &&
              grep -q '^+\?[0-9]* A GYRO 0 -65536 90$' "$RC/$c.input" || form=0 ;;
        grav) gravs=$(sed -n 's/^guest: input frame [0-9]* gravity //p' "$RC/$c-app.txt" | tr '\n' '|')
              [ "$gravs" = "0 0 512|0 0 0|-5 -512 7|" ] && [ "$(grep -c ' GRAV ' "$RC/$c.input")" -eq 3 ] &&
              grep -q '^1 A GRAV 0 0 512 TOUCH up$' "$RC/$c.input" && grep -q '^+\?[0-9]* A GRAV 0 356 368$' "$RC/$c.input" &&
              grep -q '^+\?[0-9]* none GRAV -5 -512 7$' "$RC/$c.input" || form=0 ;;
      esac
      if [ "$arc" -ne 0 ] || ! grep -aqx "t_input: command exit 4" "$RC/$c-app.txt" || [ "$rrc" -ne 4 ] ||
         [ "$(tail -n 1 "$RC/$c.input")" != "# end at frame $n" ] || [ "$form" -ne 1 ] ||
         [ -z "$dbg_a" ] || [ "$dbg_a" != "$dbg_r" ] || [ "$apt_a" != "$apt_r" ] ||
         grep -aq 'FAIL\|STOP' "$RC/$c-app.txt" "$RC/$c-rep.txt"; then
        echo "FAIL: --record-input case $c (exit $arc, replay $rrc, form $form):"; sed 's/^/      /' "$RC/$c.input" | head -n 12
        diff "$RC/$c-app.txt" "$RC/$c-rep.txt" | grep -a '^[<>] \(debug\|guest: APT\)' | head -n 4; rec_ok=0; fail=1
      fi
    done
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --input-script "$FIX/in-ok.txt" --record-input "$RC/both.input" >"$RC/both.txt" 2>&1; brc=$?
    set -e
    if [ "$brc" -ne 2 ] || [ "$(grep -a '^guest: FAIL' "$RC/both.txt")" != "guest: FAIL record-input: with --input-script the script is the record" ]; then
      echo "FAIL: --record-input with --input-script was not refused (exit $brc)"; rec_ok=0; fail=1
    fi
    # Round 150: --gx-hash, the GX fingerprint: f_boundary_draw hands one command list a frame to
    # the GPU, so with --gx-hash 2 over 6 frames it prints frames 2, 4, 6 with 2, 4, 6 lists, three
    # different hashes, and the same three lines in a second run; a bad interval is refused.
    gx1=$(sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_boundary_draw tests/guest/f_boundary_draw.c)" --frames 6 --gx-hash 2 2>&1 | grep -a '^guest: gx ' | tr '\n' '|' || true)
    gx2=$(sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_boundary_draw tests/guest/f_boundary_draw.c)" --frames 6 --gx-hash 2 2>&1 | grep -a '^guest: gx ' | tr '\n' '|' || true)
    gxform=$(echo "$gx1" | sed 's/ hash [0-9a-f]\{16\}|/|/g')
    gxdist=$(echo "$gx1" | tr '|' '\n' | sed -n 's/.* hash //p' | sort -u | wc -l)
    if [ "$gxform" != "guest: gx frame 2 lists 2|guest: gx frame 4 lists 4|guest: gx frame 6 lists 6|" ] || [ "$gxdist" -ne 3 ] || [ "$gx1" != "$gx2" ]; then
      echo "FAIL: --gx-hash: '$gx1' then '$gx2'"; rec_ok=0; fail=1
    fi
    for v in 0 1000001 -1 x 2x; do
      set +e
      sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --gx-hash "$v" >"$RC/gx-bad.txt" 2>&1; grc=$?
      set -e
      [ "$grc" -eq 2 ] && [ "$(grep -a '^guest: FAIL' "$RC/gx-bad.txt")" = "guest: FAIL gx-hash: not a number of frames from 1 to 1000000" ] ||
        { echo "FAIL: --gx-hash $v was not refused (exit $grc)"; rec_ok=0; fail=1; }
    done
    if [ "$rec_ok" -eq 1 ]; then
      echo "ok:   --record-input writes what HID took from the app (buttons, circle pad, touch, HOME, save opens as anchors, marks as comments, the gyroscope's turns, the gravity) and replays to the same HID bytes, APT notifications and turns; refused with --input-script; --gx-hash prints the command lists' fingerprint, the same in two runs"
    fi
    # Round 210: the gyroscope's log line comes where the turn starts or stops, not at a change
    # while it turns: f_hid_five_events.input turns from pair 2, turns otherwise at 4, stops at 5.
    gl=$(sh tools/run-guest.sh "$FIX/guest/f_hid_five_events.elf" 30 "$FIX/guest/guest" --frames 6 --input-script tests/guest/f_hid_five_events.input 2>&1 | grep -a '^guest: input frame [0-9]* gyro ' | tr '\n' '|' || true)
    if [ "$gl" = "guest: input frame 2 gyro 65536 -1 7|guest: input frame 5 gyro 0 0 0|" ]; then
      echo "ok:   the gyroscope's log names where the turn starts and stops, not each change of it"
    else
      echo "FAIL: gyroscope log lines: '$gl'"; fail=1
    fi
    # --- falsification of round 150: the record where the shipped cases give no evidence --------
    # (gap) b_hid_record with the stick along Y alone (CPAD 0 80) from the start and one sample
    # only once the app read frame 31 (never 30: the guest publishes pair 30's frame and then, in
    # the same idle, takes pair 30's input, so a sample the app writes on reading frame 30 is taken
    # at pair 30 or 31 as the two threads happen to run, and at pair 30 it comes before the
    # program's OpenFile of frame 30, which the record then never writes; a sample written on
    # reading frame 31 is taken at pair 31 or 32, after that open in every interleaving), the touch of pixel (0, 0) alone (only touch_down changes):
    # the three OpenFiles of frames 6, 6 and 30 are all pending when that line comes, so it must
    # count from the last (30); a record file that existed,
    # longer than the record, is made anew. (sleep) b_apt_boundary_sleep with SLEEP and a HOME
    # held through the sleep, (again) b_apt_boundary with a second HOME held until the first
    # wake-up: the record has the SLEEP and the HOMEs, the replay the same notifications and APT
    # lines. (marks) the plain case above: exactly one log and one record line per mark.
    # (link) a --record-input path that is a symbolic link is refused, its target untouched.
    # (gx) f_boundary_draw with --capture and --gx-hash 3: the fingerprint equals FNV-1a 64 over
    # every 32-bit word of every LIST record of the capture (docs/pica-capture.md) before the
    # frame, in order, and the count equals theirs.
    r150f_ok=1
    RF=$LV/rec150f; rm -rf "$RF"; mkdir -p "$RF"
    for c in gap sleep again; do
      case $c in
        gap) prog=b_hid_record; n=40; smp="0x001 0 0 cpad=0,80 at=31:0x001:0:1:0,80"
             awk 'BEGIN { for (i = 1; i <= 2000; ++i) print "9 none" }' >"$RF/$c.input" ;;
        sleep) prog=b_apt_boundary_sleep; n=50; smp="0 0 0 event=sleep later=15:home" ;;
        again) prog=b_apt_boundary; n=30; smp="0 0 0 event=home later=6:home" ;;
      esac
      src=tests/guest/$prog.c
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_input" live "$RF/$c.bin" $smp -- sh tools/run-guest.sh "$FIX/guest/$prog.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir "$prog" "$src")" --frames "$n" --boundary "$RF/$c.bin" --record-input "$RF/$c.input" >"$RF/$c-app.txt" 2>&1; arc=$?
      sh tools/run-guest.sh "$FIX/guest/$prog.elf" 30 "$FIX/guest/guest" --save-dir "$(save_dir "$prog" "$src")" --frames "$n" --input-script "$RF/$c.input" >"$RF/$c-rep.txt" 2>&1; rrc=$?
      set -e
      dbg_a=$(grep -a '^debug: ' "$RF/$c-app.txt" | tr '\n' '|'); dbg_r=$(grep -a '^debug: ' "$RF/$c-rep.txt" | tr '\n' '|')
      apt_a=$(grep -a '^guest: APT ' "$RF/$c-app.txt" | tr '\n' '|'); apt_r=$(grep -a '^guest: APT ' "$RF/$c-rep.txt" | tr '\n' '|')
      form=1
      case $c in
        gap) [ "$(sed -n 2p "$RF/$c.input")" = "1 A CPAD 0 80 TOUCH up" ] && ! grep -q '^9 none$' "$RF/$c.input" &&
             [ "$(grep -c '^# --record-input' "$RF/$c.input")" -eq 1 ] &&
             [ "$(sed -n '3,5p' "$RF/$c.input" | tr '\n' '|')" = "@ open /rec.bin|@ open /rec.bin|@ open /rec.bin|" ] &&
             [ "$(sed -n 6p "$RF/$c.input" | sed 's/^+[0-9]* //')" = "A CPAD 0 80 TOUCH 0 0" ] &&
             [ "$(grep -a '^guest: input anchor' "$RF/$c-rep.txt" | sed 's/^guest: input anchor \([0-9]\) open \/rec.bin at frame /\1 /' | tr '\n' '|')" = "1 6|2 6|3 30|" ] || form=0 ;;
        sleep) [ "$(grep -c '^[0-9]* SLEEP$' "$RF/$c.input")" -eq 1 ] && [ "$(grep -c '^[0-9]* HOME$' "$RF/$c.input")" -eq 1 ] &&
               [ "$dbg_a" = "debug: apt_boundary 3 5 6 1 11|debug: PASS apt_boundary|" ] || form=0 ;;
        again) [ "$(grep -c '^[0-9]* HOME$' "$RF/$c.input")" -eq 2 ] &&
               [ "$dbg_a" = "debug: apt_boundary 1 11 1 11|debug: PASS apt_boundary|" ] || form=0 ;;
      esac
      if [ "$arc" -ne 0 ] || ! grep -aqx "t_input: command exit 4" "$RF/$c-app.txt" || [ "$rrc" -ne 4 ] ||
         [ "$(tail -n 1 "$RF/$c.input")" != "# end at frame $n" ] || [ "$form" -ne 1 ] ||
         [ -z "$dbg_a" ] || [ "$dbg_a" != "$dbg_r" ] || [ "$apt_a" != "$apt_r" ] ||
         grep -aq 'FAIL\|STOP' "$RF/$c-app.txt" "$RF/$c-rep.txt"; then
        echo "FAIL: falsification 150, --record-input case $c (exit $arc, replay $rrc, form $form):"; sed 's/^/      /' "$RF/$c.input" | head -n 8
        diff "$RF/$c-app.txt" "$RF/$c-rep.txt" | grep -a '^[<>] \(debug\|guest: APT\)' | head -n 4; r150f_ok=0; fail=1
      fi
    done
    if [ "$(grep -ac '^guest: input mark ' "$RC/plain-app.txt")" -ne 2 ] || [ "$(grep -c '^# mark ' "$RC/plain.input")" -ne 2 ]; then
      echo "FAIL: falsification 150, marks: $(grep -ac '^guest: input mark ' "$RC/plain-app.txt") log lines, $(grep -c '^# mark ' "$RC/plain.input") record lines (want 2 and 2)"; r150f_ok=0; fail=1
    fi
    printf 'keep\n' >"$RF/target.txt"; ln -s target.txt "$RF/link.input"
    set +e
    sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --record-input "$RF/link.input" >"$RF/link.txt" 2>&1; lrc=$?
    set -e
    if [ "$lrc" -ne 2 ] || [ "$(grep -a '^guest: FAIL' "$RF/link.txt")" != "guest: FAIL record-input: cannot create the file" ] ||
       [ "$(cat "$RF/target.txt")" != "keep" ]; then
      echo "FAIL: falsification 150, --record-input through a symbolic link was not refused (exit $lrc)"; r150f_ok=0; fail=1
    fi
    set +e
    sh tools/run-guest.sh "$FIX/guest/f_boundary_draw.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_boundary_draw tests/guest/f_boundary_draw.c)" --frames 6 --gx-hash 3 --capture "$RF/gxcap" >"$RF/gx.txt" 2>&1
    set -e
    gx_log=$(sed -n 's/^guest: gx frame \([0-9]*\) lists \([0-9]*\) hash \([0-9a-f]*\)$/\1 \2 \3/p' "$RF/gx.txt" | tr '\n' '|')
    gx_cap=$(python3 - "$RF/gxcap/capture.bin" 3 6 <<'EOF'
import struct, sys
data = open(sys.argv[1], "rb").read()
at, lists, h, out = 16, 0, 14695981039346656037, {}
want = [int(a) for a in sys.argv[2:]]
while at + 16 <= len(data):
    magic, frame, size, count = struct.unpack_from("<4I", data, at)
    if magic != 0x4D415246 or size < 16:
        break
    for f in want:
        if f == frame:
            out[f] = (lists, h)
    p = at + 16
    for _ in range(count):
        kind, rsize = struct.unpack_from("<2I", data, p)
        if kind == 2:  # LIST: address, size, the list's bytes
            n = struct.unpack_from("<I", data, p + 12)[0]
            for (w,) in struct.iter_unpack("<I", data[p + 16:p + 16 + n]):
                h = ((h ^ w) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
            lists += 1
        p += rsize
    at += size
for f in want:
    if f not in out:
        out[f] = (lists, h)
print("".join("%d %d %016x|" % (f, out[f][0], out[f][1]) for f in want))
EOF
)
    if [ -z "$gx_log" ] || [ "$gx_log" != "$gx_cap" ]; then
      echo "FAIL: falsification 150, --gx-hash '$gx_log', the capture's lists '$gx_cap'"; r150f_ok=0; fail=1
    fi
    if [ "$r150f_ok" -eq 1 ]; then
      echo "ok:   falsification 150: a line after several pending anchors counts from the last; a Y-only stick; a stale record file made anew; SLEEP and held HOMEs replay; one line per mark; no record through a link; the GX fingerprint is every list's words"
    fi
    # --- falsification of round 138: an app event during a sleep, and the script's D12 ---------
    # tests/guest/b_apt_boundary_sleep.c stays 8 pairs in each stretch of a sleep; the app writes
    # SLEEP before the start and HOME once it read frame 7 (query: SLEEP_QUERY taken, no reply
    # yet), 15 (accepted: SLEEP_ACCEPTED taken, no ReplySleepNotificationComplete yet) or 23
    # (awake: SLEEP_AWAKE still queued). The HOME must be held until the sleep is over, then taken
    # (3 5 6 1 11), never queued into the sleep (APT's stops). With --input-script ("10 SLEEP")
    # and HOME written before the start, the app's event is not read (D12): 3 5 6, no app line.
    in138f_ok=1
    printf '10 SLEEP\n' >"$LV/ev138-sleep.input"
    for c in query accepted awake script; do
      ev="event=sleep"; scr=""
      want_seq="3 5 6 1 11"
      want_log="app SLEEP held|app SLEEP queued|APT notification 3|app HOME held|APT the shell opens|app HOME queued|APT notification 1|APT JumpToHomeMenu|"
      case $c in
        query) ev="$ev later=7:home" ;;
        accepted) ev="$ev later=15:home" ;;
        awake) ev="$ev later=23:home"
               want_log="app SLEEP held|app SLEEP queued|APT notification 3|APT the shell opens|app HOME held|app HOME queued|APT notification 1|APT JumpToHomeMenu|" ;;
        script) ev="event=home"; scr="--input-script $LV/ev138-sleep.input"; want_seq="3 5 6"
                want_log="APT notification 3|APT the shell opens|" ;;
      esac
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_input" live "$LV/ev138-$c.bin" 0 0 0 $ev -- sh tools/run-guest.sh "$FIX/guest/b_apt_boundary_sleep.elf" 50 "$FIX/guest/guest" --save-dir "$(save_dir b_apt_boundary_sleep tests/guest/b_apt_boundary_sleep.c)" --frames 50 --boundary "$LV/ev138-$c.bin" $scr >"$LV/ev138-$c.txt" 2>&1; erc=$?
      set -e
      seq=$(sed -n 's/^debug: apt_boundary //p' "$LV/ev138-$c.txt")
      log=$(grep -a '^guest: app \|^guest: APT ' "$LV/ev138-$c.txt" |
            sed -e 's/^guest: \(app [A-Z]*\) at frame [0-9]* \(held\|queued\).*/\1 \2/' \
                -e 's/^guest: \(APT notification [0-9]*\).*/\1/' -e 's/^guest: \(APT JumpToHomeMenu\).*/\1/' \
                -e 's/^guest: \(APT the shell opens\).*/\1/' | tr '\n' '|')
      if [ "$erc" -ne 0 ] || ! grep -aqx "t_input: command exit 4" "$LV/ev138-$c.txt" ||
         ! grep -aqx 'debug: PASS apt_boundary' "$LV/ev138-$c.txt" || grep -aq 'FAIL\|STOP' "$LV/ev138-$c.txt" ||
         [ "$(grep -a '^guest: ' "$LV/ev138-$c.txt" | tail -n 1)" != "guest: END after 50 frames" ] ||
         [ "$seq" != "$want_seq" ] || [ "$log" != "$want_log" ]; then
        echo "FAIL: b_apt_boundary_sleep case $c (exit $erc): notifications '$seq' (want '$want_seq'), log '$log' (want '$want_log')"
        grep -a '^guest: STOP\|^debug: FAIL\|^t_input' "$LV/ev138-$c.txt" | tail -n 3; in138f_ok=0; fail=1
      fi
    done
    if [ "$in138f_ok" -eq 1 ]; then
      echo "ok:   an app event during each stretch of a sleep is held until the sleep is over; with a script the app's event is not read (D12)"
    fi
    # --- the guest's audio frames into the boundary's audio ring ---
    # Under tests/boundary/t_audio live (a consumer reading the ring on its own thread, and every
    # frame), the guest with --boundary and --audio-out: the ring carries exactly the bytes of the
    # WAV's data, every audio frame once, no wait timed out, none dropped. f_dsp_frame_count makes
    # 4094 frames (the ring wraps; the guest waits at the high-water mark), t_dsp_mix_pcm the
    # mixer's tones.
    au_ok=1
    for c in "f_dsp_frame_count|--frames 1200|4|4094" "t_dsp_mix_pcm||0|8"; do
      an=${c%%|*}; r=${c#*|}; aargs=${r%%|*}; r=${r#*|}; aexit=${r%%|*}; afr=${r#*|}
      rm -f "$LV/au-$an.wav" "$LV/au-$an.raw"
      set +e
      # shellcheck disable=SC2086
      timeout -s KILL 120 "$BUILD/boundary/t_audio" live "$LV/au-$an.bin" "$LV/au-$an.raw" -- sh tools/run-guest.sh "$FIX/guest/$an.elf" 60 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir "$an" "tests/guest/$an.c")" $aargs --boundary "$LV/au-$an.bin" --audio-out "$LV/au-$an.wav" >"$LV/au-$an.txt" 2>&1; arc=$?
      set -e
      if [ "$arc" -ne 0 ] || ! grep -aqx "t_audio: command exit $aexit" "$LV/au-$an.txt" ||
         ! grep -aq "^t_audio: [0-9]* frames, $afr audio frames, timeouts guest 0 audio 0, dropped 0\$" "$LV/au-$an.txt" ||
         ! tail -c +45 "$LV/au-$an.wav" | cmp -s - "$LV/au-$an.raw"; then
        echo "FAIL: the audio ring under $an (exit $arc):"; grep -a '^t_audio\|^guest: \|^dsp:' "$LV/au-$an.txt" | tail -n 4; au_ok=0; fail=1
      fi
    done
    if [ "$au_ok" -eq 1 ]; then
      echo "ok:   the guest's audio frames cross the boundary's audio ring as --audio-out writes them (4094 and 8 frames)"
    fi
    # Review 195's falsifier: without a consumer (audio_consumer 0) the same program, which makes
    # 4094 audio frames, writes nothing into the ring: audio_written 0, nothing read, no timeout.
    set +e
    timeout -s KILL 120 "$BUILD/boundary/t_audio" live-noconsumer "$LV/au-nc.bin" "$LV/au-nc.raw" -- sh tools/run-guest.sh "$FIX/guest/f_dsp_frame_count.elf" 60 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_dsp_frame_count tests/guest/f_dsp_frame_count.c)" --frames 1200 --boundary "$LV/au-nc.bin" --audio-out "$LV/au-nc.wav" >"$LV/au-nc.txt" 2>&1; ncrc=$?
    set -e
    if [ "$ncrc" -eq 0 ] && grep -aqx 't_audio: audio_written 0' "$LV/au-nc.txt" &&
       grep -aqx 't_audio: command exit 4' "$LV/au-nc.txt" &&
       grep -aq '^t_audio: [0-9]* frames, 0 audio frames, timeouts guest 0 audio 0, dropped 0$' "$LV/au-nc.txt" &&
       [ "$(grep -a '^dsp: ' "$LV/au-nc.txt")" = "dsp: 4094 audio frames" ]; then
      echo "ok:   with no consumer the guest's 4094 audio frames never touch the audio ring (audio_written 0)"
    else
      echo "FAIL: the audio ring without a consumer (exit $ncrc):"; grep -a '^t_audio\|^guest: \|^dsp:' "$LV/au-nc.txt" | tail -n 5; fail=1
    fi
    # Round 151's falsifier: --measure's dsp time (capture.cpp, capture_dsp_begin/end) with the
    # audio ring in use. f_dsp_frame_count under t_audio live with --boundary, --capture and
    # --measure 25: the guest waits at the ring inside its audio frames (the wait stage), so a dsp
    # time that kept that wait would exceed the game's figure, which excludes it; and a dsp time
    # not reset at each block's start would grow block by block. Every line: 0 < dsp <= game; the
    # last 5 blocks' median dsp at most twice the first 5 blocks'.
    rm -rf "$LV/fm-cap" "$LV/fm.bin" "$LV/fm.raw"
    set +e
    timeout -s KILL 120 "$BUILD/boundary/t_audio" live "$LV/fm.bin" "$LV/fm.raw" -- sh tools/run-guest.sh "$FIX/guest/f_dsp_frame_count.elf" 60 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$(save_dir f_dsp_frame_count tests/guest/f_dsp_frame_count.c)" --frames 400 --capture "$LV/fm-cap" --measure 25 --boundary "$LV/fm.bin" >"$LV/fm.txt" 2>&1; fmrc=$?
    set -e
    fm_ok=$(python3 - "$LV/fm.txt" <<'PY'
import re, sys
lines = [l.rstrip("\n") for l in open(sys.argv[1], errors="replace") if l.startswith("guest: MEASURE frames ")]
pat = re.compile(r"\| game ([0-9.]+) \|.* \| wait ([0-9.]+) .* \| in the game: dsp ([0-9.]+) ms per frame")
got = [pat.search(l) for l in lines]
ok = len(lines) == 15 and all(got)
if ok:
    game = [float(m.group(1)) for m in got]
    dsp = [float(m.group(3)) for m in got]
    med = lambda v: sorted(v)[len(v) // 2]
    ok = all(0 < d <= g for d, g in zip(dsp, game)) and med(dsp[-5:]) <= 2 * med(dsp[:5]) and \
         sum(float(m.group(2)) for m in got) > 0
print(1 if ok else 0)
PY
)
    if [ "$fmrc" -eq 0 ] && grep -aqx 't_audio: command exit 4' "$LV/fm.txt" && [ "$fm_ok" = 1 ]; then
      echo "ok:   --measure's dsp time with the audio ring in use: inside the game's figure in each of 15 blocks, without the ring's wait, reset per block"
    else
      echo "FAIL: --measure's dsp time with the audio ring (exit $fmrc):"; grep -a '^t_audio\|^guest: MEASURE' "$LV/fm.txt" | tail -n 5; fail=1
    fi
    # --- end of round 078 guest checks -------------------------------------------------------
  else
    echo "FAIL: guest loader or its synthetic programs do not build:"; cat "$FIX/guest-build.txt"; fail=1
  fi
elif [ -n "${CI:-}" ]; then
  # The hosted runner has no NDK. Saying so is the point: a silent pass would read as coverage.
  echo "skip  guest loader: no NDK, qemu-arm or user namespaces on this runner (no guest check was run)"
  echo "skip  boundary header three-compiler check: no NDK on this runner (only the host compiler could run; none did)"
else
  echo "FAIL: guest loader checks need the NDK, qemu-arm and unshare (docs/toolchain.md)"; fail=1
fi

# --- --measure names the DSP's and the write-fault handler's time ---
# inside the game's: f_measure_fault under --capture --measure 1 faults once in frame 1, with
# FPSCR and d0-d15 the same after it (the program checks them); that frame's line counts the
# fault and its time, the other lines none. f_dsp_frame_count under --capture --measure 100 makes
# audio frames from its start: every line's dsp time is above 0, the frame's figures unchanged.
if [ -x "$FIX/guest/guest" ] && [ -e "$FIX/guest/f_measure_fault.elf" ] && [ -e "$FIX/guest/f_dsp_frame_count.elf" ]; then
  rm -rf "$FIX/cap-mf" "$FIX/cap-md"
  set +e
  sh tools/run-guest.sh "$FIX/guest/f_measure_fault.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 4 --capture "$FIX/cap-mf" --measure 1 >"$FIX/guest-measure-fault.txt" 2>&1; mfr=$?
  rm -rf "$FIX/cap-mf2"
  sh tools/run-guest.sh "$FIX/guest/f_measure_fault.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 4 --capture "$FIX/cap-mf2" --measure 2 >"$FIX/guest-measure-fault2.txt" 2>&1; mfr2=$?
  sh tools/run-guest.sh "$FIX/guest/f_dsp_frame_count.elf" 60 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 400 --capture "$FIX/cap-md" --measure 100 >"$FIX/guest-measure-dsp.txt" 2>&1; mdr=$?
  set -e
  # f_measure_fault: three lines (frames 1, 2, 3), the first with one fault and its time.
  mf_ok=$(python3 - "$FIX/guest-measure-fault.txt" <<'PY'
import re, sys
lines = [l for l in open(sys.argv[1], errors="replace") if l.startswith("guest: MEASURE frames ")]
pat = re.compile(r"([0-9.]+) write faults, .* \| in the game: dsp ([0-9.]+) ms per frame, the write-fault handler over the block: ([0-9]+) faults, ([0-9]+) us$")
got = [pat.search(l.rstrip("\n")) for l in lines]
ok = len(lines) == 3 and all(got)
if ok:
    faults = [int(m.group(3)) for m in got]
    us = [int(m.group(4)) for m in got]
    ok = faults == [1, 0, 0] and us[0] >= 1 and us[1] == 0 and us[2] == 0 and \
         all(float(m.group(1)) == f for m, f in zip(got, faults))
print(1 if ok else 0)
PY
)
  md_ok=$(python3 - "$FIX/guest-measure-dsp.txt" <<'PY'
import re, sys
lines = [l for l in open(sys.argv[1], errors="replace") if l.startswith("guest: MEASURE frames ")]
pat = re.compile(r"\| game ([0-9.]+) \|.* \| in the game: dsp ([0-9.]+) ms per frame, the write-fault handler over the block: ([0-9]+) faults, ([0-9]+) us$")
got = [pat.search(l.rstrip("\n")) for l in lines]
print(1 if len(lines) == 3 and all(got) and all(0 < float(m.group(2)) <= float(m.group(1)) for m in got) else 0)
PY
)
  # The review of round 151: with --measure 2 the block's fault count (1) is the per-frame mean (0.5)
  # times its 2 frames - the two figures are labelled apart and agree.
  mf2_ok=0
  if [ "$mfr2" -eq 4 ] && grep -aq '^guest: MEASURE frames 1-2, .* 0\.5 write faults, .* the write-fault handler over the block: 1 faults, [1-9][0-9]* us$' "$FIX/guest-measure-fault2.txt"; then mf2_ok=1; fi
  if [ "$mfr" -eq 4 ] && grep -aqx 'debug: PASS measure_fault' "$FIX/guest-measure-fault.txt" && [ "$mf_ok" = 1 ] && [ "$mf2_ok" = 1 ] &&
     [ "$mdr" -eq 4 ] && [ "$md_ok" = 1 ]; then
    echo "ok:   --measure names the write-fault handler's faults and time (FPSCR and d0-d15 kept across the fault) and the DSP's time inside the game's"
  else
    echo "FAIL: --measure's dsp and fault times (exit $mfr, $mfr2, $mdr):"; grep -a '^guest: MEASURE\|^debug:' "$FIX/guest-measure-fault.txt" "$FIX/guest-measure-fault2.txt" "$FIX/guest-measure-dsp.txt" | tail -n 8; fail=1
  fi
fi

# --- --measure's second line counts the faults' shape and the
# re-guard. f_measure_shape writes a known pattern (its header comment); under --capture --measure 1
# the frames 1-3 have the counts below, and without --measure no "MEASURE" line is printed at all.
if [ -x "$FIX/guest/guest" ] && [ -e "$FIX/guest/f_measure_shape.elf" ]; then
  rm -rf "$FIX/cap-ms" "$FIX/cap-ms0"
  set +e
  sh tools/run-guest.sh "$FIX/guest/f_measure_shape.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 4 --capture "$FIX/cap-ms" --measure 1 >"$FIX/guest-measure-shape.txt" 2>&1; msr=$?
  sh tools/run-guest.sh "$FIX/guest/f_measure_shape.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 4 --capture "$FIX/cap-ms0" >"$FIX/guest-measure-shape0.txt" 2>&1; ms0r=$?
  set -e
  ms_ok=$(python3 - "$FIX/guest-measure-shape.txt" <<'PY'
import re, sys
lines = [l.rstrip("\n") for l in open(sys.argv[1], errors="replace") if l.startswith("guest: MEASURE faults ")]
pat = re.compile(r"frames (\d+)-(\d+), per frame: ([0-9.]+) faults, ([0-9.]+) distinct pages, ([0-9.]+) re-faults, "
                 r"([0-9.]+) adjacent to an earlier page \| hot pages ([0-9.]+) of those ([0-9.]+) \(([0-9.]+)%\) \| "
                 r"re-guard per frame: ([0-9.]+) mprotect calls, ([0-9.]+) pages, ([0-9.]+) multi-page, "
                 r"([0-9.]+) bridgeable, ([0-9.]+) ms \(([0-9.]+) us a call\)$")
got = [pat.search(l) for l in lines]
want = [  # faults distinct refaults adjacent hot calls pages multi bridge
    (2, 1, 1, 0, 0, 1, 8, 1, 0),
    (2, 2, 0, 0, 1, 2, 16, 2, 0),
    (0, 0, 0, 0, 0, 0, 0, 0, 0)]
ok = len(lines) == 3 and all(got)
if ok:
    for m, w in zip(got, want):
        g = tuple(float(m.group(k)) for k in (3, 4, 5, 6, 7, 10, 11, 12, 13))
        ok = ok and g == tuple(float(x) for x in w)
    ok = ok and float(got[1].group(9)) == 50.0 and float(got[1].group(14)) > 0
print(1 if ok else 0)
PY
)
  if [ "$msr" -eq 4 ] && grep -aqx 'debug: PASS measure_shape' "$FIX/guest-measure-shape.txt" && [ "$ms_ok" = 1 ] &&
     [ "$ms0r" -eq 4 ] && ! grep -aq 'MEASURE' "$FIX/guest-measure-shape0.txt"; then
    echo "ok:   --measure counts the faults' shape (re-faults, distinct, adjacent, hot pages) and the re-guard's mprotect calls; nothing without --measure"
  else
    echo "FAIL: --measure's fault shape (exit $msr, $ms0r, counts $ms_ok):"; grep -a '^guest: MEASURE faults\|^debug:' "$FIX/guest-measure-shape.txt" | tail -n 5; fail=1
  fi
fi

# --- spike S43: --measure's SAVE and STALL lines. t_fs_save_write under --measure 1 changes the
# save archive once and commits once: a SAVE line for the change (the guest thread's wait for the
# helper and the view), one for the commit (the guest thread's copy and queue: what the game waits
# for) and one for the helper's durability work (runtime/hle/ipc_fs.cpp, the commit), each with its
# named steps and its thread's rusage; the helper's line may come before or after the commit's.
# f_measure_stall under --capture --measure 1 spins in frame 1: a STALL line for frame 1 whose
# process user time is at least half its game time. Without --measure neither line is printed
# (the t_ loop's own run of t_fs_save_write, and f_measure_stall under --capture alone).
if [ -x "$FIX/guest/guest" ] && [ -e "$FIX/guest/f_measure_stall.elf" ] && [ -e "$FIX/guest/t_fs_save_write.elf" ]; then
  rm -rf "$FIX/cap-mst" "$FIX/cap-mst0"
  set +e
  sh tools/run-guest.sh "$FIX/guest/t_fs_save_write.elf" 30 "$FIX/guest/guest" --title usa --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --measure 1 >"$FIX/guest-measure-save.txt" 2>&1; msvr=$?
  sh tools/run-guest.sh "$FIX/guest/f_measure_stall.elf" 60 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 4 --capture "$FIX/cap-mst" --measure 1 >"$FIX/guest-measure-stall.txt" 2>&1; mstr=$?
  sh tools/run-guest.sh "$FIX/guest/f_measure_stall.elf" 60 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 4 --capture "$FIX/cap-mst0" >"$FIX/guest-measure-stall0.txt" 2>&1; mst0r=$?
  set -e
  mst_ok=$(python3 - "$FIX/guest-measure-save.txt" "$FIX/guest-measure-stall.txt" <<'PY'
import re, sys
th = r"; (guest|helper) thread: \d+ voluntary switches, \d+ involuntary, \d+ major faults, user [0-9.]+ system [0-9.]+ ms$"
kinds = {
    "change": (re.compile(r"^guest: SAVE frame 0 change ([0-9.]+) ms: wait ([0-9.]+), view ([0-9.]+)" + th), "guest"),
    "commit": (re.compile(r"^guest: SAVE frame 0 commit ([0-9.]+) ms: copy ([0-9.]+), queue ([0-9.]+)" + th), "guest"),
    "durable": (re.compile(r"^guest: SAVE frame 0 durable ([0-9.]+) ms: undo copy\+fsync ([0-9.]+), fsync undo dir ([0-9.]+), "
                           r"rename\+fsync save-dir ([0-9.]+), apply ([0-9.]+), fsync files ([0-9.]+), fsync dir ([0-9.]+), "
                           r"rename\+fsync save-dir ([0-9.]+), remove undo ([0-9.]+)" + th), "helper"),
}
save = [l.rstrip("\n") for l in open(sys.argv[1], errors="replace") if l.startswith("guest: SAVE ")]
ok = len(save) == 3
for name, (rx, who) in kinds.items():
    m = [rx.match(l) for l in save if rx.match(l)]
    ok = ok and len(m) == 1 and m[0].group(m[0].lastindex) == who
    if ok:
        g = m[0].groups()
        steps = [float(x) for x in g[1:-1]]
        ok = abs(sum(steps) - float(g[0])) <= 0.01 * len(steps) + 0.01
stall = re.compile(r"^guest: STALL frame (\d+) game ([0-9.]+) ms of ([0-9.]+) \| in it: save ([0-9.]+) dsp ([0-9.]+) "
                   r"write-fault handler ([0-9.]+) ms \| process: \d+ voluntary switches, \d+ involuntary, "
                   r"\d+ major faults, \d+ minor, user ([0-9.]+) system ([0-9.]+) ms$")
got = [stall.match(l.rstrip("\n")) for l in open(sys.argv[2], errors="replace") if l.startswith("guest: STALL ")]
one = [m for m in got if m and m.group(1) == "1"]
ok = ok and all(got) and len(one) == 1 and float(one[0].group(2)) >= 30 and \
     float(one[0].group(2)) <= float(one[0].group(3)) and float(one[0].group(4)) == 0 and \
     float(one[0].group(7)) >= 0.5 * float(one[0].group(2))
print(1 if ok else 0)
PY
)
  if [ "$msvr" -eq 0 ] && grep -aqx 'debug: PASS fs_save_write' "$FIX/guest-measure-save.txt" && [ "$mst_ok" = 1 ] &&
     [ "$mstr" -eq 4 ] && grep -aqx 'debug: PASS measure_stall' "$FIX/guest-measure-stall.txt" &&
     [ "$mst0r" -eq 4 ] && ! grep -aq 'STALL\|SAVE' "$FIX/guest-measure-stall0.txt" && ! grep -aq '^guest: SAVE' "$FIX/guest-t_fs_save_write.txt"; then
    echo "ok:   --measure names a save's steps and their times, and a frame of 30 ms of game time or more with the process's rusage; nothing without --measure"
  else
    echo "FAIL: --measure's SAVE and STALL lines (exit $msvr, $mstr, $mst0r, lines $mst_ok):"; grep -a '^guest: SAVE\|^guest: STALL\|^debug:' "$FIX/guest-measure-save.txt" "$FIX/guest-measure-stall.txt" | tail -n 6; fail=1
  fi
fi

# --- capture.cpp's write tracking: fault ahead and the bridged re-guard. f_fault_ahead under
# --capture --measure 1: each frame's faults and re-guard calls and pages as its header comment
# says; f_bridge_limit likewise (the bridge spans 8 guarded pages, not 9; the 8th page ahead of a
# fault is dirty, its write without a fault is recorded); the two c_ programs, killed under
# --capture as without it (their header comments).
if [ -x "$FIX/guest/guest" ] && [ -e "$FIX/guest/f_fault_ahead.elf" ] && [ -e "$FIX/guest/f_bridge_limit.elf" ] &&
   [ -e "$FIX/guest/c_ahead_freed.elf" ] && [ -e "$FIX/guest/c_bridge_freed.elf" ]; then
  rm -rf "$FIX/cap-fa" "$FIX/cap-fbl" "$FIX/cap-fca" "$FIX/cap-fcb"
  set +e
  sh tools/run-guest.sh "$FIX/guest/f_fault_ahead.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 5 --capture "$FIX/cap-fa" --measure 1 >"$FIX/guest-fa.txt" 2>&1; echo "$?" >"$FIX/guest-fa.rc"
  sh tools/run-guest.sh "$FIX/guest/f_bridge_limit.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 4 --capture "$FIX/cap-fbl" --measure 1 >"$FIX/guest-fbl.txt" 2>&1; echo "$?" >"$FIX/guest-fbl.rc"
  (ulimit -c 0; sh tools/run-guest.sh "$FIX/guest/c_ahead_freed.elf" 30 "$FIX/guest/guest" --capture "$FIX/cap-fca" >"$FIX/guest-fa-a.txt" 2>&1); far=$?
  (ulimit -c 0; sh tools/run-guest.sh "$FIX/guest/c_bridge_freed.elf" 30 "$FIX/guest/guest" --capture "$FIX/cap-fcb" >"$FIX/guest-fa-b.txt" 2>&1); fbr=$?
  set -e
  fa_ok=$(python3 - "$FIX/guest-fa.txt" "$FIX/guest-fbl.txt" <<'PY'
import re, sys
pat = re.compile(r"per frame: ([0-9.]+) faults, .* re-guard per frame: ([0-9.]+) mprotect calls, ([0-9.]+) pages,")
want = {  # per frame 1..: faults, guard calls, guard pages
    0: [(2, 1, 18), (3, 3, 3), (2, 1, 19), (0, 0, 0)],
    1: [(2, 1, 26), (2, 2, 18), (0, 0, 0)]}
ok = True
for k, path in enumerate(sys.argv[1:3]):
    got = [pat.search(l) for l in open(path, errors="replace") if l.startswith("guest: MEASURE faults ")]
    ok = ok and len(got) == len(want[k]) and all(got) and \
        [tuple(float(m.group(j)) for j in (1, 2, 3)) for m in got] == [tuple(float(x) for x in w) for w in want[k]]
print(1 if ok else 0)
PY
)
  if [ "$(cat "$FIX/guest-fa.rc")" -eq 4 ] && [ "$(cat "$FIX/guest-fbl.rc")" -eq 4 ] &&
     grep -aqx 'debug: PASS fault_ahead' "$FIX/guest-fa.txt" && grep -aqx 'debug: PASS bridge_limit' "$FIX/guest-fbl.txt" &&
     [ "$fa_ok" = 1 ]; then
    echo "ok:   a write fault unguards up to 8 pages ahead and the re-guard bridges up to 8 guarded pages (fewer faults and mprotect calls), stops at a freed or read-only page, not 9 pages"
  else
    echo "FAIL: the fault ahead and the bridged re-guard (exit $(cat "$FIX/guest-fa.rc") $(cat "$FIX/guest-fbl.rc"), counts $fa_ok):"; grep -a '^guest: MEASURE faults\|^debug:' "$FIX/guest-fa.txt" "$FIX/guest-fbl.txt" | cut -c1-160 | tail -n 10; fail=1
  fi
  for c in a b; do
    eval "rc=\$f${c}r"
    if [ "$rc" -eq 139 ] && grep -aq '^debug: VRAM read$' "$FIX/guest-fa-$c.txt" &&
       ! grep -aq '^debug: PASS\|^debug: FAIL' "$FIX/guest-fa-$c.txt" &&
       grep -a '^guest: STOP ' "$FIX/guest-fa-$c.txt" | head -n 1 | grep -aq "$abort_re"; then
      echo "ok:   under --capture the access to a freed linear page still kills the process ($c)"
    else
      echo "FAIL: c_ahead_freed / c_bridge_freed ($c) under --capture was not killed (exit $rc):"; tail -n 3 "$FIX/guest-fa-$c.txt"; fail=1
    fi
  done
fi

# (4) Review 136, capture: the first and last byte of a page and of a 32-byte block of the linear
# heap (tests/guest/f_capture_heap_edge.c, tests/capture-heap-edge-check.py).
if [ -x "$FIX/guest/guest" ] && [ -e "$FIX/guest/f_capture_heap_edge.elf" ]; then
  rm -rf "$FIX/cap-he"
  set +e
  sh tools/run-guest.sh "$FIX/guest/f_capture_heap_edge.elf" 30 "$FIX/guest/guest" --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 3 --capture "$FIX/cap-he" >"$FIX/guest-cap-he.txt" 2>&1; che=$?
  python3 tests/capture-heap-edge-check.py "$FIX/cap-he" >"$FIX/capture-heap-edge.txt" 2>&1
  set -e
  if [ "$che" -eq 4 ] && grep -qx 'CAPTURE HEAP EDGE: PASS 4 frames, the model equals the guest heap at 3 commands' "$FIX/capture-heap-edge.txt"; then
    echo "ok:   the capture records a change in the first or last byte of a page and of a block"
  else
    echo "FAIL: the capture of f_capture_heap_edge (exit $che):"; cat "$FIX/capture-heap-edge.txt"; fail=1
  fi
fi
# (5) Round 089, capture's write tracking (review 186): every writer of the linear heap reaches
# the recording - the program's own store into a page protected by a compare, FSFile Read's
# pread (a kernel write, no fault), a service's memcpy (CFG), a page committed after the
# tracking began, a second store after the page was protected again
# (tests/guest/f_capture_track.c, tests/capture-track-check.py); and a write to a page freed
# after a compare protected it still kills the process under --capture (c_capture_freed, run
# without --capture by the c_ loop above).
if [ -x "$FIX/guest/guest" ] && [ -e "$FIX/guest/f_capture_track.elf" ] && [ -e "$FIX/guest/c_capture_freed.elf" ]; then
  rm -rf "$FIX/cap-tr" "$FIX/cap-fr"
  set +e
  sh tools/run-guest.sh "$FIX/guest/f_capture_track.elf" 30 "$FIX/guest/guest" --title usa --romfs "$FIX/guest/romfs.bin:0x1000:0x1800" --save-dir "$(mktemp -d)" --frames 4 --capture "$FIX/cap-tr" >"$FIX/guest-cap-tr.txt" 2>&1; ctr=$?
  python3 tests/capture-track-check.py "$FIX/cap-tr" >"$FIX/capture-track.txt" 2>&1
  (ulimit -c 0; sh tools/run-guest.sh "$FIX/guest/c_capture_freed.elf" 30 "$FIX/guest/guest" --capture "$FIX/cap-fr" >"$FIX/guest-cap-fr.txt" 2>&1); cfr=$?
  set -e
  if [ "$ctr" -eq 4 ] && grep -aqx 'debug: PASS capture_track' "$FIX/guest-cap-tr.txt" &&
     grep -qx 'CAPTURE TRACK: PASS 5 frames, the model equals the guest heap at 4 commands' "$FIX/capture-track.txt"; then
    echo "ok:   the capture's write tracking records every writer of the linear heap (store, pread, service, new page)"
  else
    echo "FAIL: the capture of f_capture_track (exit $ctr):"; cat "$FIX/capture-track.txt"; tail -n 3 "$FIX/guest-cap-tr.txt"; fail=1
  fi
  if [ "$cfr" -eq 139 ] && grep -aq '^debug: VRAM read$' "$FIX/guest-cap-fr.txt" &&
     ! grep -aq '^debug: PASS\|^debug: FAIL' "$FIX/guest-cap-fr.txt" &&
       grep -a '^guest: STOP ' "$FIX/guest-cap-fr.txt" | head -n 1 | grep -aq "$abort_re"; then
    echo "ok:   under --capture a write to a freed linear page still kills the process"
  else
    echo "FAIL: c_capture_freed under --capture was not killed (exit $cfr):"; tail -n 3 "$FIX/guest-cap-fr.txt"; fail=1
  fi
fi
# --- end of round 069 ---------------------------------------------------------------------------

# --- --svc-trace and tools/trace-diff.py ----------------------
# (1) --svc-trace writes each call with its thread, and at SendSyncRequest the request's first
# four words and a ret line with the reply's; the stderr svc lines stay as they were; a file that
# cannot be made is refused before the game starts.
if [ -x "$FIX/guest/guest" ] && [ -e "$FIX/guest/s_apt_no_commands.elf" ]; then
  TD="$FIX/trace-diff"; rm -rf "$TD"; mkdir -p "$TD"
  ROMFS="$FIX/guest/romfs.bin:0x1000:0x1800"
  set +e
  sh tools/run-guest.sh "$FIX/guest/s_apt_no_commands.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$TD/save-trace" --svc-trace "$TD/t.txt" >"$TD/log.txt" 2>&1; trc=$?
  sh tools/run-guest.sh "$FIX/guest/s_apt_no_commands.elf" 30 "$FIX/guest/guest" --romfs "$ROMFS" --save-dir "$TD/save-plain" >"$TD/plain.txt" 2>&1
  sh tools/run-guest.sh "$FIX/guest/smoke.elf" 30 "$FIX/guest/guest" --svc-trace "$TD/no-such-dir/t.txt" >"$TD/bad.txt" 2>&1; brc=$?
  set -e
  got=$(grep -a '^svc 0x32\|^ret' "$TD/t.txt" | sed 's/ r0=.* site=/ site=/' | sed 's/^\(ret th=1\) site=[0-9a-f]* /\1 /' | tr '\n' '|')
  want='svc 0x32 th=1 site=*cmd=00050100,3a545041,00000055,00000005|ret th=1 r0=00000000 reply=00050042,00000000,*|svc 0x32 th=1 site=*cmd=002d0000,*|'
  # shellcheck disable=SC2254
  case "$got" in
    $want) shape=1 ;;
    *) shape=0 ;;
  esac
  if [ "$trc" -eq 3 ] && [ "$shape" -eq 1 ] && [ "$(grep -c '^svc 0x2d th=1 ' "$TD/t.txt")" -eq 1 ] &&
     [ "$(grep -a '^svc ' "$TD/log.txt")" = "$(grep -a '^svc ' "$TD/plain.txt")" ] &&
     [ "$brc" -eq 2 ] && grep -q '^guest: FAIL svc-trace: cannot create the file$' "$TD/bad.txt" &&
     ! grep -q '^guest: enter' "$TD/bad.txt"; then
    echo "ok:   --svc-trace writes the thread, the request's and the reply's words, keeps the log, and refuses a bad file"
  else
    echo "FAIL: --svc-trace (exit $trc, bad file exit $brc): $got"; fail=1
  fi
fi
# (2) tools/trace-diff.py on synthetic traces: other handle values, thread numbers and
# interleaving are no difference; a changed result is, with both values; a request one side
# makes more is an "only in" run and does not shift the later replies.
e() { printf 'svc 0x32 th=%s r0=%s r1=00000000 r2=00000000 r3=00000000 r4=1ff82080 lr=00000000 site=%s cmd=%s\n' "$@"; }
r() { printf 'ret th=%s site=%s r0=00000000 reply=%s\n' "$@"; }
TS="$FIX/trace-diff-syn"; rm -rf "$TS"; mkdir -p "$TS"
{ e 1 00010003 00100010 00010002,00000020,00000000,00000000; r 1 00100010 00010040,00000000,00000000,00000000
  e 1 00010003 00100020 00050100,3a545041,00000055,00000005; r 1 00100020 00050042,00000000,04000000,00010005
  echo 'svc 0x08 th=1 r0=00000018 r1=00447f48 r2=005b9368 r3=005b9368 r4=fffffffe lr=0030dcac site=0042218c'
  e 2 00010005 00100030 00010040,00000000,00000000,00000000; r 2 00100030 00010080,00000000,00000000,00000000
  e 1 00010005 00100040 00020080,00000000,00000000,00000000; r 1 00100040 00020040,00000000,00000000,00000000
  e 1 00010005 00100060 00030000,00000000,00000000,00000000; r 1 00100060 00030040,00000000,00000000,00000000
} >"$TS/ours.txt"
azahar() {  # <th=1's 2nd APT result> <1: a poll more before it>
  e 1 00020004 00100010 00010002,00000020,00000000,00000000; r 1 00100010 00010040,00000000,00000000,00000000
  e 1 00020004 00100020 00050100,3a545041,00000055,00000005; r 1 00100020 00050042,00000000,04000000,00030009
  e 1 00030009 00100040 00020080,00000000,00000000,00000000; r 1 00100040 00020040,00000000,00000000,00000000
  if [ "$2" -eq 1 ]; then e 1 00030009 00100050 00040000,00000000,00000000,00000000; r 1 00100050 00040040,00000000,00000000,00000000; fi
  e 3 00030009 00100030 00010040,00000000,00000000,00000000; r 3 00100030 00010080,00000000,00000000,00000000
  e 1 00030009 00100060 00030000,00000000,00000000,00000000; r 1 00100060 00030040,"$1",00000000,00000000
}
azahar 00000000 0 >"$TS/same.txt"; azahar c8a0cc02 0 >"$TS/result.txt"; azahar 00000000 1 >"$TS/poll.txt"
set +e
python3 tools/trace-diff.py "$TS/ours.txt" "$TS/same.txt" >"$TS/same.out" 2>&1; d1=$?
python3 tools/trace-diff.py "$TS/ours.txt" "$TS/result.txt" >"$TS/result.out" 2>&1; d2=$?
python3 tools/trace-diff.py "$TS/ours.txt" "$TS/poll.txt" >"$TS/poll.out" 2>&1; d3=$?
python3 tools/trace-diff.py sites "$TS/ours.txt" >"$TS/sites.out" 2>&1; d4=$?
set -e
if [ "$d1" -eq 0 ] && grep -qx 'trace-diff: no difference' "$TS/same.out" &&
   [ "$d2" -eq 1 ] && grep -qx '  ours:   site 00100060 APT:U cmd 00030000 -> r0 00000000 reply 00030040 result 00000000' "$TS/result.out" &&
   grep -qx '  azahar: site 00100060 APT:U cmd 00030000 -> r0 00000000 reply 00030040 result c8a0cc02' "$TS/result.out" &&
   [ "$d3" -eq 1 ] && grep -qx '  only in azahar: APT:U cmd 00040000 (request): 1, first at our request 4' "$TS/poll.out" &&
   ! grep -q '^  reply:' "$TS/poll.out" &&
   [ "$d4" -eq 0 ] && [ "$(tr '\n' '|' <"$TS/sites.out")" = "100010 32|100020 32|100030 32|100040 32|100060 32|42218c 8|" ]; then
  echo "ok:   trace-diff names handles by service and threads by first request, reports a changed result and a request more"
else
  echo "FAIL: trace-diff (exits $d1 $d2 $d3 $d4)"; cat "$TS/same.out" "$TS/result.out" "$TS/poll.out" | head -20; fail=1
fi

# --- savestates -------------------------------------
# tests/guest/state.sh: t_state_kinds and t_state_memory saved at every frame and loaded in a new
# process print the uninterrupted run's lines, byte for byte (and one chained save and load); a
# state from another image, cut short, of another version or with a record of the wrong size is
# refused by name; a save while --record-input records is refused and changes nothing else.
if [ -x "$FIX/guest/guest" ] && [ -e "$FIX/guest/t_state_kinds.elf" ] && [ -e "$FIX/guest/t_state_memory.elf" ]; then
  # The scripts ran as the background chains started after the build (top of this file).
  set +e
  # shellcheck disable=SC2086
  [ -z "${state_pid:-}" ] || wait $state_pid
  set -e
  if grep -q '^STATE: PASS' "$FIX/state.txt"; then
    echo "ok:   savestates: $(sed -n 's/^STATE: PASS //p' "$FIX/state.txt") (tests/guest/state.sh)"
  else
    echo "FAIL: savestates (tests/guest/state.sh):"; cat "$FIX/state.txt"; fail=1
  fi
  # tests/guest/state_hostile.sh: a state whose records are well formed but one of whose stored
  # addresses no run could have stored ends by name before guest memory is touched.
  if grep -q '^STATE-HOSTILE: PASS' "$FIX/state-hostile.txt"; then
    echo "ok:   savestates: a stored address no run could have stored is refused by name, $(sed -n 's/^STATE-HOSTILE: PASS //p' "$FIX/state-hostile.txt") (tests/guest/state_hostile.sh)"
  else
    echo "FAIL: savestates (tests/guest/state_hostile.sh):"; cat "$FIX/state-hostile.txt"; fail=1
  fi
  # tests/guest/state_services.sh: programs using the services saved at their frames and loaded
  # in a new process (with an empty --save-dir: the state brings the save files) print the
  # uninterrupted run's lines.
  if grep -q '^STATE-SERVICES: PASS' "$FIX/state-services.txt"; then
    echo "ok:   savestates of the services: $(sed -n 's/^STATE-SERVICES: PASS //p' "$FIX/state-services.txt") (tests/guest/state_services.sh)"
  else
    echo "FAIL: savestates of the services (tests/guest/state_services.sh):"; cat "$FIX/state-services.txt"; fail=1
  fi
  # tests/guest/state_frames.sh (round 185): f_boundary_draw saved and loaded with --capture and
  # with --boundary under pica-live, and through the app's requests, shows the pictures of the
  # run that was never stopped; a damaged renderer.bin is refused by name.
  if [ -x "$BUILD/pica-live" ] && [ -x "$BUILD/pica-replay" ] && [ -e "$FIX/guest/f_boundary_draw.elf" ]; then
    if grep -q '^STATE-FRAMES: PASS' "$FIX/state-frames.txt"; then
      echo "ok:   savestates with frame records (--capture, --boundary, the app's requests): $(sed -n 's/^STATE-FRAMES: PASS //p' "$FIX/state-frames.txt") (tests/guest/state_frames.sh)"
    else
      echo "FAIL: savestates with frame records (tests/guest/state_frames.sh):"; cat "$FIX/state-frames.txt"; fail=1
    fi
    # tests/guest/state_behind.sh: the files written by a thread while the game goes on (the app's
    # saves): the same pictures after a load, the run's end waits for them, their syncs come in the
    # power-loss order, and a kill at any of the thread's calls leaves a whole state or the older one.
    if grep -q '^STATE-BEHIND: PASS' "$FIX/state-behind.txt"; then
      sed -n '/^skip  /p' "$FIX/state-behind.txt"
      echo "ok:   savestates written behind the game: $(sed -n 's/^STATE-BEHIND: PASS //p' "$FIX/state-behind.txt") (tests/guest/state_behind.sh)"
    else
      echo "FAIL: savestates written behind the game (tests/guest/state_behind.sh):"; cat "$FIX/state-behind.txt"; fail=1
    fi
  fi
  # tests/guest/state_live.sh: --state-saves live (the app's load on the device, D43) leaves the
  # player's save files byte for byte; copy (the host's, the default) refuses a --save-dir with any.
  if grep -q '^STATE-LIVE: PASS' "$FIX/state-live.txt"; then
    echo "ok:   savestates and the player's saves: a live load leaves --save-dir's files byte for byte and brings none of the state's, a copy load refuses a --save-dir with files, $(sed -n 's/^STATE-LIVE: PASS //p' "$FIX/state-live.txt") (tests/guest/state_live.sh)"
  else
    echo "FAIL: savestates and the player's saves (tests/guest/state_live.sh):"; cat "$FIX/state-live.txt"; fail=1
  fi
  # tests/guest/state_fuse.sh: a state replaced without RENAME_EXCHANGE, as on
  # Android's shared storage (FUSE answers EINVAL), and a save killed between its two renames.
  if grep -q '^STATE-FUSE: PASS' "$FIX/state-fuse.txt"; then
    echo "ok:   savestates without RENAME_EXCHANGE (FUSE): a second save replaces the first through <dir>.old, a save killed between its renames put back at the next load or save, a foreign <dir>.old refused by name and kept, $(sed -n 's/^STATE-FUSE: PASS //p' "$FIX/state-fuse.txt") (tests/guest/state_fuse.sh)"
  else
    echo "FAIL: savestates without RENAME_EXCHANGE (tests/guest/state_fuse.sh):"; cat "$FIX/state-fuse.txt"; fail=1
  fi
  # tests/guest/save_kill.sh: a SIGKILL at every step of t_fs_save_kill's two
  # commits, and of the next run's recovery; the next run finds the last commit's files.
  if grep -q '^SAVE-KILL-SYNTH: PASS' "$FIX/save-kill.txt"; then
    echo "ok:   the save archive's commit under kills: $(sed -n 's/^SAVE-KILL-SYNTH: PASS //p' "$FIX/save-kill.txt") (tests/guest/save_kill.sh)"
  else
    echo "FAIL: the save archive's commit under kills (tests/guest/save_kill.sh):"; cat "$FIX/save-kill.txt"; fail=1
  fi
  # tests/guest/save_kill_first.sh: the same when the first change after a commit is a SetSize
  # of an existing file or a DeleteFile, and a commit with nothing changed.
  if grep -q '^SAVE-KILL-FIRST: PASS' "$FIX/save-kill-first.txt"; then
    echo "ok:   the save archive's commit under kills, first change a SetSize or a DeleteFile: $(sed -n 's/^SAVE-KILL-FIRST: PASS //p' "$FIX/save-kill-first.txt") (tests/guest/save_kill_first.sh)"
  else
    echo "FAIL: the save archive's commit under kills, first change a SetSize or a DeleteFile (tests/guest/save_kill_first.sh):"; cat "$FIX/save-kill-first.txt"; fail=1
  fi
  # tests/guest/save_lock.sh: a guest kept out of a held --save-dir
  # changes nothing there (not even the start's recovery) and stops by name after about 4 s.
  if grep -q '^SAVE-LOCK: PASS' "$FIX/save-lock.txt"; then
    echo "ok:   a guest kept out of a held save folder: $(sed -n 's/^SAVE-LOCK: PASS //p' "$FIX/save-lock.txt") (tests/guest/save_lock.sh)"
  else
    echo "FAIL: a guest kept out of a held save folder (tests/guest/save_lock.sh):"; cat "$FIX/save-lock.txt"; fail=1
  fi
  # tests/guest/save_helper.sh: the save's helper thread - a failure stops by name, END waits for it.
  if grep -q '^SAVE-HELPER: PASS' "$FIX/save-helper.txt"; then
    echo "ok:   the save's helper thread: $(sed -n 's/^SAVE-HELPER: PASS //p' "$FIX/save-helper.txt") (tests/guest/save_helper.sh)"
  else
    echo "FAIL: the save's helper thread (tests/guest/save_helper.sh):"; cat "$FIX/save-helper.txt"; fail=1
  fi
  # tests/guest/save_kill_syscalls.sh: kills at every host call that changes the save directory,
  # not only at the hook's steps (strace; a named skip without it).
  if grep -q '^SAVE-KILL-SYSCALLS: PASS' "$FIX/save-kill-syscalls.txt"; then
    echo "ok:   the save archive's commit under kills at every host call: $(sed -n 's/^SAVE-KILL-SYSCALLS: PASS //p' "$FIX/save-kill-syscalls.txt") (tests/guest/save_kill_syscalls.sh)"
  elif grep -q '^skip  ' "$FIX/save-kill-syscalls.txt"; then
    tail -n 1 "$FIX/save-kill-syscalls.txt"
  else
    echo "FAIL: the save archive's commit under kills at every host call (tests/guest/save_kill_syscalls.sh):"; cat "$FIX/save-kill-syscalls.txt"; fail=1
  fi
  # tests/guest/save_order.sh: the helper's fsyncs come in the power-loss order (strace's trace),
  # which no kill sees; tests/guest/save_stop_drain.sh: a STOP during a slowed helper job waits.
  for so in "save-quit:SAVE-QUIT:save_quit:normal save on quit" "save-order:SAVE-ORDER:save_order:the save's power-loss order" "save-stop-drain:SAVE-STOP-DRAIN:save_stop_drain:a STOP drains the save's helper"; do
    sf=${so%%:*} so=${so#*:}; sk=${so%%:*} so=${so#*:}; sn=${so%%:*} sd=${so#*:}
    if grep -q "^$sk: PASS" "$FIX/$sf.txt"; then
      echo "ok:   $sd: $(sed -n "s/^$sk: PASS //p" "$FIX/$sf.txt") (tests/guest/$sn.sh)"
    elif grep -q '^skip  ' "$FIX/$sf.txt"; then
      tail -n 1 "$FIX/$sf.txt"
    else
      echo "FAIL: $sd (tests/guest/$sn.sh):"; cat "$FIX/$sf.txt"; fail=1
    fi
  done
fi

# --- the build builds the guest -----------------------------------
# build/guest/guest is a target of the build (CMakeLists.txt, target guest), so a guest source
# newer than the binary rebuilds it and a stale guest cannot survive `cmake --build`. Up to date,
# the build leaves it alone; after a touch of a .cpp and of a header of runtime/hle (contents
# unchanged), it rebuilds it each time. Round 122: the touches land on a copy of the tree with
# its own build directory, never on the working tree (a touch there made every later build of
# the guest rebuild it, and raced with a parallel build): the check ends by verifying the tree's
# own files kept their modification times.
GCXX=$GUEST_NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi34-clang++
if [ -x "$GCXX" ] && command -v cmake >/dev/null 2>&1; then
  GSRC=$FIX/guest-rebuild-src; GBLD=$FIX/guest-rebuild-build; gr_ok=1
  rm -rf "$GSRC" "$GBLD"; mkdir -p "$GSRC"
  hdr=$(ls runtime/hle/*.h | head -n 1)
  mt_before=$(stat -c %Y runtime/hle/svc.cpp "$hdr" CMakeLists.txt)
  set +e
  # Only the files git tracks or would track (the ROM image, core files, .claude/worktrees and
  # runs/ of a main checkout are ignored or are not source: copying them cost ~15 s there); a
  # tree without git copies all but build/ and .git.
  if git ls-files -co --exclude-standard -z >"$FIX/guest-rebuild-files" 2>/dev/null &&
     [ -s "$FIX/guest-rebuild-files" ]; then
    tar --null --ignore-failed-read -T "$FIX/guest-rebuild-files" -cf - 2>/dev/null | tar -xf - -C "$GSRC" || gr_ok=0
  else
    tar --exclude=./build --exclude=./.git -cf - . | tar -xf - -C "$GSRC" || gr_ok=0
  fi
  cmake -S "$GSRC" -B "$GBLD" >"$FIX/guest-target-cfg.txt" 2>&1 || gr_ok=0
  GB=$GBLD/guest/guest
  cmake --build "$GBLD" --target guest >"$FIX/guest-target-0.txt" 2>&1 || gr_ok=0
  [ -x "$GB" ] || gr_ok=0
  touch -r "$GB" "$FIX/guest-stamp"
  cmake --build "$GBLD" --target guest >"$FIX/guest-target-1.txt" 2>&1 || gr_ok=0
  if grep -q 'GUEST BUILD: PASS' "$FIX/guest-target-1.txt" || [ "$GB" -nt "$FIX/guest-stamp" ]; then
    gr_ok=0; echo "      the build rebuilt an up-to-date guest"
  fi
  for src in runtime/hle/svc.cpp "$hdr"; do
    touch -r "$GB" "$FIX/guest-stamp"
    touch "$GSRC/$src"
    cmake --build "$GBLD" --target guest >"$FIX/guest-target-2.txt" 2>&1 || gr_ok=0
    if ! grep -q 'GUEST BUILD: PASS' "$FIX/guest-target-2.txt" || ! [ "$GB" -nt "$FIX/guest-stamp" ]; then
      gr_ok=0; echo "      a touched $src did not rebuild $GB"; tail -n 3 "$FIX/guest-target-2.txt"
    fi
  done
  set -e
  if [ "$mt_before" != "$(stat -c %Y runtime/hle/svc.cpp "$hdr" CMakeLists.txt)" ]; then
    gr_ok=0; echo "      the check changed a modification time in the working tree"
  fi
  if [ "$gr_ok" -eq 1 ]; then
    echo "ok:   the build rebuilds the guest after a touched runtime/hle source and header, and leaves an up-to-date one alone (on a copy; the tree untouched)"
  else
    echo "FAIL: the build does not keep the guest current (CMakeLists.txt target guest)"; fail=1
  fi
elif [ -n "${CI:-}" ]; then
  echo "skip  guest rebuild check: no NDK on this runner (the build has no guest target)"
else
  echo "FAIL: the guest rebuild check needs the NDK and a configured $BUILD (cmake -B $BUILD)"; fail=1
fi


area_done guest
