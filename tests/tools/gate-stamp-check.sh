#!/bin/sh
# The full stage's gate stamp (tools/preflight.sh, section 0), on a scratch repository: the
# repository's own preflight.sh, test-areas.sh and tests/run.sh over stub areas (docs, code), a
# stub ROM stage, a stub APK build, a stub guard, a one-target cmake build and a fake NDK/SDK.
# Every stub notes in a log that it ran, so a case sees whether the stage ran in full or reused.
#
# Usage: sh tests/tools/gate-stamp-check.sh <scratch dir> [<source root>]
#   <source root> (default: this repository) is where preflight.sh, test-areas.sh and
#   tests/run.sh are copied from: a revert experiment points it at a mutated copy.
# Last line: GATE STAMP CHECK: PASS <n> cases, or GATE STAMP CHECK: FAIL.
set -u
W=$(mkdir -p "$1" && cd "$1" && pwd)
SRC=$(cd "${2:-$(dirname "$0")/../..}" && pwd)
R=$W/repo
WT=$W/wt2
ST=$W/stamps
SDK=$W/sdk
LOG=$W/ran.log
rm -rf "$R" "$WT" "$ST" "$SDK"
mkdir -p "$R/tools" "$R/tests/docs" "$R/tests/code" "$R/tests/rom" "$R/app" "$R/src" "$R/docs" "$ST"

# The fake NDK/SDK: the files preflight looks for, so the guest build and the APK are not skipped.
for f in ndk/27.2.12479018/toolchains/llvm/prebuilt/linux-x86_64/bin/armv7a-linux-androideabi34-clang++ \
         ndk/27.2.12479018/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android34-clang++ \
         build-tools/35.0.0/aapt2 platforms/android-34/android.jar; do
  mkdir -p "$SDK/$(dirname "$f")"; printf '#!/bin/sh\n' >"$SDK/$f"; chmod +x "$SDK/$f"
done

cp "$SRC/tools/preflight.sh" "$SRC/tools/test-areas.sh" "$R/tools/"
cp "$SRC/tests/run.sh" "$R/tests/run.sh"
printf '#!/bin/sh\necho guard >>"$STUB_LOG"\n[ -z "${STUB_GUARD_FAIL:-}" ] || { echo "GUARD: stub red"; exit 1; }\necho "GUARD: ok"\n' >"$R/tools/guard-repo.sh"
for a in docs code; do
  A=$(printf '%s' "$a" | tr a-z A-Z)
  printf '#!/bin/sh\necho %s >>"$STUB_LOG"\n[ -z "${STUB_%s_FAIL:-}" ] || { echo "FAIL: stub"; exit 1; }\necho "AREA %s: PASS"\n' "$a" "$A" "$a" >"$R/tests/$a/run.sh"
done
printf '#!/bin/sh\necho rom >>"$STUB_LOG"\n[ -z "${STUB_ROM_SKIP:-}" ] || echo "skip  $STUB_ROM_SKIP: stub"\necho "ROM STAGE: PASS (stub)"\n' >"$R/tests/rom/run.sh"
printf '#!/bin/sh\necho apk >>"$STUB_LOG"\necho "APP BUILD: PASS"\n' >"$R/app/build.sh"
printf 'cmake_minimum_required(VERSION 3.16)\nproject(stub NONE)\nadd_custom_target(stub ALL COMMAND sh ${CMAKE_SOURCE_DIR}/src/build.sh)\n' >"$R/CMakeLists.txt"
printf '#!/bin/sh\n[ -z "${STUB_BUILD_FAIL:-}" ]\n' >"$R/src/build.sh"
printf 'int x;\n' >"$R/src/code.c"
printf 'int w;\n' >"$R/src/old.c"
printf 'notes\n' >"$R/docs/notes.md"
printf 'build/\n' >"$R/.gitignore"

gr() { env -u GIT_DIR -u GIT_INDEX_FILE -u GIT_WORK_TREE git -C "$R" -c user.name=t -c user.email=t@t -c commit.gpgsign=false "$@" >/dev/null 2>&1; }
gr init -q -b main
gr add -A
gr commit -q -m base
mkdir -p "$R/build/guest"; printf '#!/bin/sh\n' >"$R/build/guest/guest"; chmod +x "$R/build/guest/guest"

# pf <dir> [VAR=value...]: one full stage in <dir>; its output in $OUT, exit in $RC, the stubs
# that ran (sorted, one line) in $RAN.
pf() {
  d=$1; shift
  : >"$LOG"
  OUT=$(cd "$d" && env -u GIT_DIR -u GIT_INDEX_FILE -u GIT_WORK_TREE -u BUILD -u OOT_GATE_STAMP \
        -u OOT_GATE_STAMPS -u AREA_ROOT -u DEVICE_FRAMES OOT_HEAVY_HELD=1 AREA_LIST="docs code" \
        ANDROID_NDK="$SDK/ndk/27.2.12479018" ANDROID_SDK="$SDK" STUB_LOG="$LOG" OOT_GATE_STAMPS="$ST" \
        "$@" sh tools/preflight.sh 2>&1)
  RC=$?
  RAN=$(sort "$LOG" | tr '\n' ' ')
}
n=0; bad=0
ok() { n=$((n + 1)); echo "ok:   $1"; }
no() { n=$((n + 1)); bad=1; echo "FAIL: $1 (exit $RC, ran [$RAN])"; printf '%s\n' "$OUT" | grep -E '^(stamp|PREFLIGHT|FAIL|ok:   full)' | sed 's/^/      /'; }
FULL="apk code docs guard rom "
HIT="docs guard "
has() { printf '%s\n' "$OUT" | grep -q -- "$1"; }
verdict() { printf '%s\n' "$OUT" | grep '^PREFLIGHT' | tail -n 1; }
nstamps() { find "$1" -maxdepth 1 -type f ! -name '.tmp.*' | wc -l; }

# C1: the same code state is reused; a commit of docs-only paths keeps the code state.
pf "$R"
if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has '^stamp: written for code state ' && [ "$(nstamps "$ST")" -eq 1 ] &&
   [ "$(verdict)" = "PREFLIGHT: PASS" ]; then ok "C1 a first full stage runs everything and writes a stamp"
else no "C1 a first full stage runs everything and writes a stamp"; fi
f=$(find "$ST" -maxdepth 1 -type f | head -n 1)
if grep -q '^epoch=[0-9]*$' "$f" && grep -q '^date=20' "$f" && grep -qx 'skipped=' "$f" && grep -q '^time=time  full stage: ' "$f"; then
  ok "C1 the stamp holds the date, the skipped list and the stage's time line"
else n=$((n + 1)); bad=1; echo "FAIL: the stamp's fields:"; sed 's/^/      /' "$f"; fi
pf "$R"
if [ "$RC" -eq 0 ] && [ "$RAN" = "$HIT" ] && has '^ok:   full stage reused: code state [0-9a-f]\{12\}, passed 20' &&
   [ "$(verdict)" = "PREFLIGHT: PASS (reused)" ]; then ok "C1 the second full stage on the same tree reuses the stamp (build, docs, guard)"
else no "C1 the second full stage on the same tree reuses the stamp"; fi
printf 'more notes\n' >>"$R/docs/notes.md"; printf 'x\n' >"$R/docs/new.md"; printf 'r\n' >"$R/ROADMAP.md"
gr add -A; gr commit -q -m docs
pf "$R"
if [ "$RC" -eq 0 ] && [ "$RAN" = "$HIT" ]; then ok "C1 after a commit of docs-only paths (changed, added) the stamp is reused"
else no "C1 after a commit of docs-only paths the stamp is reused"; fi

# C2: any other change, an added or removed path, or a mode change runs everything.
c2() { # c2 <what> : commit the change already made, then expect a full run
  gr add -A; gr commit -q -m "$1"
  pf "$R"
  if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has '^stamp: none for code state '; then ok "C2 $1 runs the full stage"
  else no "C2 $1 runs the full stage"; fi
}
printf 'int y;\n' >>"$R/src/code.c"; c2 "a changed code file"
printf 'int z;\n' >"$R/src/new.c"; c2 "an added code file"
gr rm -q src/old.c; c2 "a removed code file"
chmod +x "$R/src/code.c"; c2 "a mode change"
printf '# expect: x\n' >"$R/tests/rom/check.sh"; c2 "a ROM-stage path (tests/rom/, no area but not docs-only)"
gr mv src/code.c src/moved.c; c2 "a renamed code file"

# C3: a dirty or untracked tree neither reads nor writes a stamp; a staged change is the index.
before=$(nstamps "$ST")
printf 'dirty\n' >>"$R/docs/notes.md"
pf "$R"
if [ "$RAN" = "$FULL" ] && has '^stamp: not used (the work tree differs from the index)' && [ "$(nstamps "$ST")" -eq "$before" ]; then
  ok "C3 a modified (unstaged) file on a stamped code state: full run, no stamp read or written"
else no "C3 a modified file: full run, no stamp"; fi
gr checkout -- docs/notes.md
printf 'u\n' >"$R/docs/untracked.md"
pf "$R"
if [ "$RAN" = "$FULL" ] && has '^stamp: not used (untracked files)' && [ "$(nstamps "$ST")" -eq "$before" ]; then
  ok "C3 an untracked file on a stamped code state: full run, no stamp read or written"
else no "C3 an untracked file: full run, no stamp"; fi
rm -f "$R/docs/untracked.md"
gr update-index --assume-unchanged src/build.sh
pf "$R"
if [ "$RAN" = "$FULL" ] && has '^stamp: not used (assume-unchanged'; then ok "C3 an assume-unchanged entry: full run, no stamp read"
else no "C3 an assume-unchanged entry: full run"; fi
gr update-index --no-assume-unchanged src/build.sh
# The merge gate: a merge in progress with everything staged reads the stamp of its code state.
gr checkout -q -b side; printf 'side\n' >>"$R/docs/notes.md"; gr commit -q -am side; gr checkout -q main
gr merge --no-commit --no-ff side
pf "$R"
if [ "$RC" -eq 0 ] && [ "$RAN" = "$HIT" ] && [ -f "$R/.git/MERGE_HEAD" ]; then ok "C3 a merge in progress (--no-commit, all staged) reuses its code state's stamp"
else no "C3 a merge in progress reuses its code state's stamp"; fi
gr merge --abort

# C4: a skip beyond the allowlist, or a failed run, writes no stamp; an allowed skip does.
printf 'int c4;\n' >>"$R/src/moved.c"; gr commit -q -am c4
pf "$R" STUB_ROM_SKIP="ROM check foo"
if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has '^stamp: not written (skipped beyond "device goldens": ROM check foo)' &&
   has '^PREFLIGHT: PASS (skipped: ROM check foo'; then ok "C4 a run that skipped a ROM check writes no stamp"
else no "C4 a run that skipped a ROM check writes no stamp"; fi
pf "$R" ANDROID_SDK="$W/no-sdk"
if [ "$RC" -eq 0 ] && has '^stamp: not written (skipped beyond "device goldens": app APK build)'; then ok "C4 a run without the APK build writes no stamp"
else no "C4 a run without the APK build writes no stamp"; fi
pf "$R" ANDROID_NDK="$W/no-ndk"
if [ "$RC" -eq 0 ] && has '^stamp: not written (skipped beyond "device goldens": guest build)'; then ok "C4 a run without the guest build writes no stamp"
else no "C4 a run without the guest build writes no stamp"; fi
pf "$R" STUB_CODE_FAIL=1
if [ "$RC" -eq 1 ] && [ "$(verdict)" = "PREFLIGHT: FAIL" ] && ! has '^stamp: written'; then ok "C4 a failed run writes no stamp"
else no "C4 a failed run writes no stamp"; fi
pf "$R"
if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has '^stamp: none for code state '; then ok "C4 after those runs the code state still has no stamp"
else no "C4 after those runs the code state still has no stamp"; fi
printf 'int c4b;\n' >>"$R/src/moved.c"; gr commit -q -am c4b
pf "$R" STUB_ROM_SKIP="device goldens"
k=$(printf '%s\n' "$OUT" | sed -n 's/^stamp: written for code state //p')
pf "$R"
if [ -n "$k" ] && [ "$RAN" = "$HIT" ] && [ "$(verdict)" = "PREFLIGHT: PASS (reused; skipped: device goldens — not checked, not green)" ]; then
  ok "C4 an allowed skip (device goldens) writes a stamp, and its hit names that skip in the verdict"
else no "C4 an allowed skip writes a stamp named in the reused verdict"; fi
pf "$R" OOT_GATE_STAMP=off STUB_CODE_FAIL=1
sf=$(find "$ST" -maxdepth 1 -type f -name "$k*" | head -n 1)
if [ "$RC" -eq 1 ] && [ -n "$sf" ] && has '^stamp: kept: code state '; then ok "C4 a failed run keeps the existing stamp of its code state and says so"
else no "C4 a failed run keeps the existing stamp and says so"; fi

# C5: a hit still fails on a red docs area, guard or build.
for v in STUB_DOCS_FAIL STUB_GUARD_FAIL STUB_BUILD_FAIL; do
  pf "$R" "$v=1"
  if [ "$RC" -eq 1 ] && has '^stamp: code state .* passed the full stage' && [ "$(verdict)" = "PREFLIGHT: FAIL" ] && ! has '^PREFLIGHT: PASS'; then
    ok "C5 a hit with $v fails"
  else no "C5 a hit with $v fails"; fi
done

# The off switch runs everything on a stamped code state.
pf "$R" OOT_GATE_STAMP=off
if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has '^stamp: not used (OOT_GATE_STAMP=off)'; then ok "OOT_GATE_STAMP=off runs the full stage on a stamped code state"
else no "OOT_GATE_STAMP=off runs the full stage"; fi

# The age: a stamp older than 7 days is not used, and deleted (then rewritten by the full run).
sf=$(find "$ST" -maxdepth 1 -type f -name "$k*" | head -n 1)
sed -i "s/^epoch=.*/epoch=$(( $(date +%s) - 8 * 24 * 3600 ))/" "$sf"
pf "$R" STUB_CODE_FAIL=1
if [ "$RC" -eq 1 ] && [ "$RAN" = "$FULL" ] && has 'older than 7 days or unreadable; deleted' && [ ! -e "$sf" ]; then
  ok "a stamp older than 7 days is not used and is deleted"
else no "a stamp older than 7 days is not used and is deleted"; fi
pf "$R"
if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && [ -e "$sf" ]; then ok "the full run after the expiry writes the stamp again"
else no "the full run after the expiry rewrote the stamp"; fi
sed -i "s/^epoch=.*/epoch=$(( $(date +%s) - 6 * 24 * 3600 ))/" "$sf"
pf "$R"
if [ "$RAN" = "$HIT" ]; then ok "a stamp 6 days old is still used"
else no "a stamp 6 days old is still used"; fi

# Two worktrees share the stamps in the repository's git data (no OOT_GATE_STAMPS).
gr worktree add -q --detach "$WT" main
mkdir -p "$WT/build/guest"; cp "$R/build/guest/guest" "$WT/build/guest/guest"
pf "$R" OOT_GATE_STAMPS=
first=$RAN
pf "$WT" OOT_GATE_STAMPS=
if [ "$first" = "$FULL" ] && [ "$RAN" = "$HIT" ] && [ "$(nstamps "$R/.git/oot-gate-stamps")" -eq 1 ] && [ ! -e "$WT/oot-gate-stamps" ]; then
  ok "two worktrees of one repository share a stamp under its git common dir"
else no "two worktrees share a stamp"; fi
st() { env -u GIT_DIR -u GIT_INDEX_FILE -u GIT_WORK_TREE git -C "$1" status --porcelain 2>&1; }
if [ -z "$(st "$WT")" ] && [ -z "$(st "$R")" ]; then
  ok "no stamp lands in a work tree"
else n=$((n + 1)); bad=1; echo "FAIL: a gate run left files in a work tree"; fi

if [ "$bad" -eq 0 ]; then echo "GATE STAMP CHECK: PASS $n cases"; else echo "GATE STAMP CHECK: FAIL"; exit 1; fi
