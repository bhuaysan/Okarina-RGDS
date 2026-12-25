#!/bin/sh
# tests/docs: the cheap gates every change runs: CI wiring, preflight's gates, the HLE status lines.
# Run by tests/run.sh, or alone: sh tests/docs/run.sh
. "$(dirname "$0")/../lib.sh"

# CI wiring: the workflow must call the one preflight script and may only name
# scripts that exist. An earlier ci.yml named romtool/tests/run.sh and
# tests/isa/run.sh behind `if [ -f ... ]` guards; neither ever existed, so the
# job passed while testing nothing.
if python3 -c '
import pathlib, re
raw = pathlib.Path(".github/workflows/ci.yml").read_text(encoding="utf-8")
wf = "\n".join(l.split("#", 1)[0] for l in raw.splitlines())  # live YAML only
named = set(re.findall(r"[A-Za-z0-9_./-]*(?:tools|tests|romtool)/[A-Za-z0-9_./-]+\.(?:sh|py)", wf))
missing = sorted(p for p in named if not pathlib.Path(p).exists())
assert re.search(r"^\s*fetch-depth:\s*0\s*$", wf, re.M), "CI needs full history"
assert not missing, f"ci.yml names scripts that do not exist: {missing}"
assert "tools/preflight.sh" in named, "ci.yml does not call tools/preflight.sh"
assert "if [ -f" not in wf, "ci.yml still guards steps with `if [ -f`, which hides a missing script"
print(f"{len(named)} script(s) named, all present")
'; then
  echo "ok:   CI calls preflight and names only existing scripts"
else
  echo "FAIL: CI wiring (.github/workflows/ci.yml)"; fail=1
fi

if grep -q "tests/run.sh" tools/preflight.sh &&
   grep -q "guard-repo.sh --history" tools/preflight.sh &&
   grep -q "cmake --build" tools/preflight.sh; then
  echo "ok:   preflight runs build plus the gates"
else
  echo "FAIL: tools/preflight.sh lost one of the gates"; fail=1
fi

# First-time players install one APK and open settings in the game.
if sed -n '/^## Install$/,/^## Controls$/p' README.md | grep -qF 'Okarina.apk' &&
   sed -n '/^## Settings$/,/^## /p' README.md | grep -qF '**Top screen size**' &&
   ! sed -n '/^## Install$/,/^## Problems$/p' README.md | grep -qiF builder; then
  echo "ok:   README covers Android installation and in-game settings"
else
  echo "FAIL: check the Android installation and settings instructions in README.md"
  fail=1
fi

# Inspect the actual child of each stage without starting a recursive build.
if python3 tests/docs/preflight-cpus.py; then
  echo "ok:   local preflight CPU limits, opt-out and CI"
else
  echo "FAIL: preflight CPU limits"; fail=1
fi

# HLE status lives at the handler: every SVC() line of runtime/hle/svc_list.inc ends
# with its status, every service srv: hands out has one `// HLE-STATUS [<name>]` line, and every
# kernel call of docs/hle-services.md is in svc_list.inc. tools/hle-status.py prints the table.
if res=$(python3 tools/hle-status.py --check 2>&1); then
  echo "ok:   HLE status lines at the handlers: $res"
else
  echo "FAIL: HLE status lines (tools/hle-status.py --check): $res"; fail=1
fi

area_done docs
