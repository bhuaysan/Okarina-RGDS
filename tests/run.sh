#!/bin/sh
# romtool test gate: runs against synthetic fixtures only (no game data).
set -eu
cd "$(dirname "$0")/.."

BUILD=${BUILD:-build}
ROMTOOL="$BUILD/romtool"
FIX=build/fixtures
mkdir -p "$FIX"

[ -x "$ROMTOOL" ] || { echo "FAIL: build romtool first (cmake --build $BUILD)"; exit 1; }

python3 tests/fixtures/make_fixture.py "$FIX/good.cci" >/dev/null
python3 tests/fixtures/make_fixture.py "$FIX/bad-exheader.cci" --tamper-exheader >/dev/null
python3 tests/fixtures/make_fixture.py "$FIX/bad-exefs.cci" --tamper-exefs >/dev/null

fail=0
expect() { # expect <exit-code> <label> <cmd...>
  want=$1; label=$2; shift 2
  set +e
  out=$("$@" 2>&1); code=$?
  set -e
  if [ "$code" -ne "$want" ]; then
    echo "FAIL: $label (exit $code, want $want)"
    echo "$out" | sed 's/^/      /'
    fail=1
  else
    echo "ok:   $label"
  fi
  LAST_OUT=$out
}

expect 0 "verif accepts a well-formed dump"      "$ROMTOOL" verif "$FIX/good.cci"
case "$LAST_OUT" in
  *"exheader sha256"*"decrypted + intact"*) echo "ok:   verif reports the decryption check" ;;
  *) echo "FAIL: verif did not report the exheader check"; fail=1 ;;
esac

expect 1 "verif rejects a bad exheader hash"     "$ROMTOOL" verif "$FIX/bad-exheader.cci"
expect 1 "verif rejects an exefs outside range"  "$ROMTOOL" verif "$FIX/bad-exefs.cci"
expect 0 "list works"                            "$ROMTOOL" list "$FIX/good.cci"
expect 0 "list --json works"                     "$ROMTOOL" list "$FIX/good.cci" --json

# platform gcc links libstdc++ without the static runtime flag on some hosts
expect 0 "extract writes files"                  "$ROMTOOL" extract "$FIX/good.cci" --out "$FIX/out1"
expect 0 "extract is repeatable"                 "$ROMTOOL" extract "$FIX/good.cci" --out "$FIX/out2"

if diff -q "$FIX/out1/manifest.json" "$FIX/out2/manifest.json" >/dev/null 2>&1; then
  echo "ok:   manifest is deterministic"
else
  echo "FAIL: manifest differs between runs"; fail=1
fi

for f in exefs/code.bin exefs/banner exefs/logo; do
  [ -s "$FIX/out1/$f" ] || { echo "FAIL: missing $f"; fail=1; }
done
grep -q '"code.bin"' "$FIX/out1/manifest.json" || { echo "FAIL: manifest lacks code.bin"; fail=1; }

expect 0 "elf emits an analysable image"          "$ROMTOOL" elf "$FIX/good.cci" --out "$FIX/elf"
python3 - "$FIX/elf/code.elf" <<'PYEOF'
import struct, sys
d = open(sys.argv[1], 'rb').read()
assert d[:4] == b'\x7fELF', "magic"
assert d[4] == 1 and d[5] == 1, "ELFCLASS32 + little endian"
etype, machine = struct.unpack_from('<HH', d, 16)
entry, phoff = struct.unpack_from('<II', d, 24)
phnum = struct.unpack_from('<H', d, 44)[0]
ptype, off, vaddr, _, filesz, memsz, flags = struct.unpack_from('<IIIIIII', d, phoff)
assert (etype, machine) == (2, 40), f"ET_EXEC/EM_ARM, got {etype}/{machine}"
assert entry == vaddr == 0x100000, "entry/base"
assert phnum == 1 and ptype == 1, "one PT_LOAD"
assert filesz == memsz == len(d) - off, "segment covers the blob"
assert flags & 1 and flags & 4, "R+X"
assert vaddr % 0x1000 == off % 0x1000, "PT_LOAD alignment congruence"
print("ok:   elf header/segment validated")
PYEOF

if [ -s "$FIX/out1/romfs-names.txt" ] && grep -qx "actor" "$FIX/out1/romfs-names.txt"; then
  echo "ok:   romfs name inventory recovered"
else
  echo "FAIL: romfs name inventory empty"; fail=1
fi

# Assumption ledger: structural check so it cannot rot into decoration.
if python3 -c '
import re, sys
txt = open("docs/assumptions.md", encoding="utf-8").read()
rows = [l for l in txt.splitlines() if re.match(r"^\|\s*A\d+\s*\|", l)]
assert rows, "no A-rows"
allowed = {"verified", "open", "invalidated", "projection"}
bad = []
for r in rows:
    cells = [c.strip() for c in r.strip().strip("|").split("|")]
    if len(cells) != 6 or not all(cells):
        bad.append((cells[0] if cells else "?", "column count/empties"))
        continue
    status = re.sub(r"[*_`]", "", cells[2]).split()[0].lower()
    if status not in allowed:
        bad.append((cells[0], "status " + status))
assert not bad, bad
assert any("invalidated" in r for r in rows), "no invalidated row recorded"
print(f"ledger: {len(rows)} rows ok")
'; then
  echo "ok:   assumption ledger is well-formed"
else
  echo "FAIL: docs/assumptions.md malformed"; fail=1
fi

if grep -q "keep / kill / needs-more" docs/spikes/README.md; then
  echo "ok:   spike rules present"
else
  echo "FAIL: docs/spikes/README.md missing verdict rule"; fail=1
fi

# Review process: the artifact template must keep its required fields, and the
# reviewer profile must keep the falsification contract.
if python3 -c '
txt = open("docs/reviews/README.md", encoding="utf-8").read()
need = ["Round:", "Claims under review", "## Verified", "## Not verified",
        "## Verdict", "## Plan impact", "accept-with-fixes"]
missing = [n for n in need if n not in txt]
assert not missing, missing
'; then
  echo "ok:   review artifact template complete"
else
  echo "FAIL: docs/reviews/README.md lost required fields"; fail=1
fi

if python3 -c '
import tomllib
d = tomllib.load(open(".vibe/agents/perf-verifier.toml", "rb"))
assert d["agent_type"] == "subagent"
ins = d["instructions"]
assert "FALSIFICATION" in ins and "accept-with-fixes" in ins
'; then
  echo "ok:   perf-verifier carries the falsification contract"
else
  echo "FAIL: perf-verifier.toml missing the review contract"; fail=1
fi

# Session-handover hook: must emit one parseable JSON object (anything else is
# a hook "failure" that silently drops the context).
if python3 tools/session-context.py | python3 -c '
import json, sys
d = json.load(sys.stdin)
ctx = d["hook_specific_output"]["additional_context"]
assert "Derived repository state" in ctx and len(ctx) > 100
'; then
  echo "ok:   session-context hook emits valid JSON"
else
  echo "FAIL: session-context hook output is not a usable payload"; fail=1
fi

if python3 -c '
import tomllib
h = tomllib.load(open(".vibe/hooks.toml", "rb"))["hooks"]
assert any(x["type"] == "session_start" for x in h)
'; then
  echo "ok:   .vibe/hooks.toml declares a session_start hook"
else
  echo "FAIL: .vibe/hooks.toml missing or unparseable"; fail=1
fi

[ "$fail" -eq 0 ] && echo "ROMTOOL TESTS: PASS" || { echo "ROMTOOL TESTS: FAIL"; exit 1; }
