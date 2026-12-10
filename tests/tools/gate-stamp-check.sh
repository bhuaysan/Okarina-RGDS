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
  printf '#!/bin/sh\necho %s >>"$STUB_LOG"\n[ -z "${STUB_%s_FAIL:-}" ] || { echo "FAIL: stub"; exit 1; }\n[ -z "${STUB_BREAK_GIT:-}" ] || touch "$STUB_BREAK_GIT"\necho "AREA %s: PASS"\n' "$a" "$A" "$a" >"$R/tests/$a/run.sh"
done
# The default area list (tests/run.sh's ALL) for the cases that run without AREA_LIST: the other
# areas pass at once, "tools" is the code stub.
for a in romtool recomp pica app builder builder-apk guest boundary tools; do
  mkdir -p "$R/tests/$a"
  printf '#!/bin/sh\necho "AREA %s: PASS"\n' "$a" >"$R/tests/$a/run.sh"
done
cp "$R/tests/code/run.sh" "$R/tests/tools/run.sh"; sed -i 's/^echo "AREA code: PASS"$/echo "AREA tools: PASS"/' "$R/tests/tools/run.sh"
# The code area runs STUB_MIDRUN (a shell command, in the repository) while the gates run.
printf '[ -z "${STUB_MIDRUN:-}" ] || sh -c "$STUB_MIDRUN" >/dev/null 2>&1\n' >>"$R/tests/code/run.sh"
# A stub git first on PATH (only for the cases that set PATH to it): every call fails with 128 when
# STUB_GIT_FAIL=ALL or the file $W/gitbroken exists (an area creates it mid-run: the repository
# breaking while the gates run), a call whose arguments hold STUB_GIT_FAIL fails, one that holds
# STUB_GIT_EMPTY prints nothing; the rest go to the real git.
REALGIT=$(command -v git)
mkdir -p "$W/gitstub"
cat >"$W/gitstub/git" <<EOF
#!/bin/sh
a=" \$* "
if [ "\${STUB_GIT_FAIL:-}" = ALL ] || [ -e "$W/gitbroken" ]; then echo "fatal: stub broken" >&2; exit 128; fi
case "\$a" in *"\${STUB_GIT_FAIL:-@none@}"*) echo "fatal: stub" >&2; exit 128 ;; esac
case "\$a" in *"\${STUB_GIT_EMPTY:-@none@}"*) exit 0 ;; esac
exec "$REALGIT" "\$@"
EOF
chmod +x "$W/gitstub/git"
rm -f "$W/gitbroken"
GPATH="$W/gitstub:$PATH"
printf '#!/bin/sh\necho rom >>"$STUB_LOG"\n[ -z "${STUB_ROM_SKIP:-}" ] || echo "skip  $STUB_ROM_SKIP: stub"\necho "ROM STAGE: PASS (stub)"\n' >"$R/tests/rom/run.sh"
printf '#!/bin/sh\necho apk >>"$STUB_LOG"\necho "APP BUILD: PASS"\n' >"$R/app/build.sh"
printf 'cmake_minimum_required(VERSION 3.16)\nproject(stub NONE)\nadd_custom_target(stub ALL COMMAND sh ${CMAKE_SOURCE_DIR}/src/build.sh)\n' >"$R/CMakeLists.txt"
printf '#!/bin/sh\n[ -z "${STUB_BUILD_FAIL:-}" ]\n' >"$R/src/build.sh"
printf 'int x;\n' >"$R/src/code.c"
printf 'int w;\n' >"$R/src/old.c"
printf 'notes\n' >"$R/docs/notes.md"
printf 'profiles\n' >"$R/docs/perf.md"
printf 'build/\n' >"$R/.gitignore"

gr() { env -u GIT_DIR -u GIT_INDEX_FILE -u GIT_WORK_TREE -u GIT_COMMON_DIR -u GIT_OBJECT_DIRECTORY git -C "$R" -c user.name=t -c user.email=t@t -c commit.gpgsign=false "$@" >/dev/null 2>&1; }
gr init -q -b main || { echo "GATE STAMP CHECK: FAIL (git init failed)"; exit 1; }
gr add -A
gr commit -q -m base
mkdir -p "$R/build/guest"; printf '#!/bin/sh\n' >"$R/build/guest/guest"; chmod +x "$R/build/guest/guest"

# pf <dir> [VAR=value...]: one full stage in <dir>; its output in $OUT, exit in $RC, the stubs
# that ran (sorted, one line) in $RAN.
pf() {
  d=$1; shift
  : >"$LOG"
  OUT=$(cd "$d" && env -u GIT_DIR -u GIT_INDEX_FILE -u GIT_WORK_TREE -u GIT_COMMON_DIR -u GIT_OBJECT_DIRECTORY -u BUILD -u OOT_GATE_STAMP \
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
# docs/perf.md is read by tests/tools/perf-tools-check.py (round 290): not docs-only, so a change runs all.
printf 'renamed profile\n' >"$R/docs/perf.md"; c2 "a changed docs/perf.md (read by a tools test)"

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

# Falsify round 290: the refusals and the verdict that the cases above leave open.
# A hit adds this run's skips to the stamp's: both are named in the verdict.
sed -i 's/^skipped=.*/skipped=device goldens/' "$sf"
pf "$R" ANDROID_NDK="$W/no-ndk"
if [ "$RC" -eq 0 ] && [ "$RAN" = "$HIT" ] &&
   [ "$(verdict)" = "PREFLIGHT: PASS (reused; skipped: device goldens; guest build — not checked, not green)" ]; then
  ok "a hit names the stamp's skips and its own (no guest build) in the verdict"
else no "a hit names the stamp's skips and its own in the verdict"; fi
sed -i 's/^skipped=.*/skipped=/' "$sf"
# A truncated stamp (no epoch) is not used, and deleted.
: >"$sf"
pf "$R"
if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has 'older than 7 days or unreadable; deleted' && grep -q '^epoch=[0-9]' "$sf"; then
  ok "an empty stamp file is not used, deleted, and the full run writes it again"
else no "an empty stamp file is not used and is deleted"; fi
# A foreign index (GIT_INDEX_FILE, as under the pre-commit hook) and a skip-worktree entry: no read.
before=$(nstamps "$ST")
pf "$R" GIT_INDEX_FILE="$R/.git/index"
if [ "$RAN" = "$FULL" ] && has '^stamp: not used (GIT_INDEX_FILE is set' && [ "$(nstamps "$ST")" -eq "$before" ]; then
  ok "GIT_INDEX_FILE set on a stamped code state: full run, no stamp read or written"
else no "GIT_INDEX_FILE set: full run, no stamp"; fi
gr update-index --skip-worktree src/build.sh
pf "$R"
if [ "$RAN" = "$FULL" ] && has '^stamp: not used (assume-unchanged or skip-worktree' && [ "$(nstamps "$ST")" -eq "$before" ]; then
  ok "a skip-worktree entry on a stamped code state: full run, no stamp read or written"
else no "a skip-worktree entry: full run, no stamp"; fi
gr update-index --no-skip-worktree src/build.sh
# Unmerged paths (a conflicted merge, the work tree resolved but not staged): no read, no write.
gr checkout -q -b c290; printf 'int a;\n' >"$R/src/conf.c"; gr add -A; gr commit -q -m a; gr checkout -q main
printf 'int b;\n' >"$R/src/conf.c"; gr add -A; gr commit -q -m b
pf "$R"
before=$(nstamps "$ST")
gr merge c290
gr checkout --ours src/conf.c
pf "$R"
if [ "$RAN" = "$FULL" ] && has '^stamp: not used (unmerged paths)' && [ "$(nstamps "$ST")" -eq "$before" ]; then
  ok "unmerged paths: full run, no stamp read or written"
else no "unmerged paths: full run, no stamp"; fi
gr merge --abort
# A skip whose name is only part of an allowed one is beyond the allowlist.
printf 'int f1;\n' >>"$R/src/moved.c"; gr commit -q -am f1
pf "$R" STUB_ROM_SKIP="goldens"
if [ "$RC" -eq 0 ] && has '^stamp: not written (skipped beyond "device goldens": goldens)' && [ "$(nstamps "$ST")" -eq "$before" ]; then
  ok "a skip named part of an allowed one (goldens) writes no stamp"
else no "a skip named part of an allowed one writes no stamp"; fi
# The code state changing while the gates run (a code file staged mid-run): no stamp, for either state.
pf "$R" STUB_MIDRUN='printf "int m;\n" >src/mid.c && git add src/mid.c'
if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has '^stamp: not written (the code state changed while the gates ran)' &&
   [ "$(nstamps "$ST")" -eq "$before" ]; then
  ok "a code change staged while the gates run: the passed run writes no stamp"
else no "a code change staged while the gates run writes no stamp"; fi
gr commit -q -m mid
pf "$R"

# C6: a failing git fails closed. On a stamped code state, a git that exits 128 (all calls, or one
# of them) or lists no file reads no stamp and writes none: a full run with "git failed".
before=$(nstamps "$ST")
g6() { # g6 <label> <want line part> <VAR=value...>
  l=$1; w=$2; shift 2
  pf "$R" PATH="$GPATH" "$@"
  if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has "^stamp: not used (git failed: $w" && ! has '^stamp: written' &&
     [ "$(nstamps "$ST")" -eq "$before" ] && [ ! -e "$R/.git/oot-gate-stamps" ]; then ok "C6 $l: full run, no stamp read or written"
  else no "C6 $l: full run, no stamp read or written"; fi
}
g6 "every git call exits 128" "git rev-parse" STUB_GIT_FAIL=ALL
g6 "git ls-files --unmerged exits 128" "git ls-files --unmerged exited 128" STUB_GIT_FAIL="ls-files --unmerged"
g6 "git ls-files -v exits 128" "git ls-files -v exited 128" STUB_GIT_FAIL="ls-files -v"
g6 "git diff exits 128" "git diff --quiet exited 128" STUB_GIT_FAIL="diff --quiet"
g6 "git ls-files --others exits 128" "git ls-files --others" STUB_GIT_FAIL="ls-files --others"
g6 "git ls-files -s exits 128" "git -c core.quotePath=false ls-files -s exited 128" STUB_GIT_FAIL="ls-files -s"
g6 "git ls-files -s lists nothing" "git ls-files -s listed no file" STUB_GIT_EMPTY="ls-files -s"
g6 "git rev-parse --git-common-dir exits 128 (default stamp dir)" "git rev-parse --path-format=absolute --git-common-dir" \
  STUB_GIT_FAIL="--git-common-dir" OOT_GATE_STAMPS= AREA_LIST=
# The repository breaking while the gates run (an area makes every later git call fail): no stamp.
printf 'int c6;\n' >>"$R/src/moved.c"; gr commit -q -am c6
pf "$R" PATH="$GPATH" STUB_BREAK_GIT="$W/gitbroken"
rm -f "$W/gitbroken"
if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has '^stamp: none for code state ' &&
   has '^stamp: not written (at the end: git failed: ' && [ "$(nstamps "$ST")" -eq "$before" ]; then
  ok "C6 git breaking while the gates run: the passed run writes no stamp"
else no "C6 git breaking while the gates run writes no stamp"; fi
pf "$R"
if [ "$RAN" = "$FULL" ] && has '^stamp: none for code state '; then ok "C6 after it the code state still has no stamp"
else no "C6 after it the code state still has no stamp"; fi

# Stub areas (AREA_LIST or AREA_ROOT, the test driver's) say nothing of the real code state: with
# either set and no OOT_GATE_STAMPS of the test's own, no stamp is read or written.
before=$(nstamps "$ST")
pf "$R" OOT_GATE_STAMPS=
if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has '^stamp: not used (stub areas)$' && ! has '^stamp: written' &&
   [ ! -e "$R/.git/oot-gate-stamps" ]; then ok "C7 AREA_LIST set without OOT_GATE_STAMPS: full run, no stamp read or written"
else no "C7 AREA_LIST set without OOT_GATE_STAMPS: full run, no stamp"; fi
pf "$R" OOT_GATE_STAMPS= AREA_LIST= AREA_ROOT=tests
if [ "$RC" -eq 0 ] && [ "$RAN" = "$FULL" ] && has '^stamp: not used (stub areas)$' && ! has '^stamp: written' &&
   [ ! -e "$R/.git/oot-gate-stamps" ]; then ok "C7 AREA_ROOT set without OOT_GATE_STAMPS: full run, no stamp read or written"
else no "C7 AREA_ROOT set without OOT_GATE_STAMPS: full run, no stamp"; fi
pf "$R"
if [ "$RAN" = "$HIT" ] && ! has 'stub areas' && [ "$(nstamps "$ST")" -eq "$before" ]; then
  ok "C7 with OOT_GATE_STAMPS set the stub areas still use the stamps (the tests' own directory)"
else no "C7 with OOT_GATE_STAMPS set the stub areas still use the stamps"; fi

# Two worktrees share the stamps in the repository's git data (no OOT_GATE_STAMPS).
gr worktree add -q --detach "$WT" main
mkdir -p "$WT/build/guest"; cp "$R/build/guest/guest" "$WT/build/guest/guest"
pf "$R" OOT_GATE_STAMPS= AREA_LIST=
first=$RAN
pf "$WT" OOT_GATE_STAMPS= AREA_LIST=
if [ "$first" = "$FULL" ] && [ "$RAN" = "$HIT" ] && [ "$(nstamps "$R/.git/oot-gate-stamps")" -eq 1 ] && [ ! -e "$WT/oot-gate-stamps" ]; then
  ok "two worktrees of one repository share a stamp under its git common dir"
else no "two worktrees share a stamp"; fi
st() { env -u GIT_DIR -u GIT_INDEX_FILE -u GIT_WORK_TREE -u GIT_COMMON_DIR -u GIT_OBJECT_DIRECTORY git -C "$1" status --porcelain 2>&1; }
if [ -z "$(st "$WT")" ] && [ -z "$(st "$R")" ]; then
  ok "no stamp lands in a work tree"
else n=$((n + 1)); bad=1; echo "FAIL: a gate run left files in a work tree"; fi

if [ "$bad" -eq 0 ]; then echo "GATE STAMP CHECK: PASS $n cases"; else echo "GATE STAMP CHECK: FAIL"; exit 1; fi
