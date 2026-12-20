#!/bin/sh
# The app with its host display and the real guest. The fixture commits before its first
# frame. Hold the helper inside the first live file sync, after the undo copy is in place.
set -eu
cd "$(dirname "$0")/../.."
command -v strace >/dev/null || { echo "skip  save on quit: no strace"; exit 0; }
T=$(mktemp -d "$1.XXXXXX")
FX=$2
APP=$3
trap 'rm -rf "$T"' EXIT
cat >"$T/guest" <<'EOF'
#!/bin/sh
image=$1; shift
exec strace -f -q -o /dev/null -e trace=fsync -e "inject=fsync:delay_enter=2s:when=$SYNC$ERROR" \
  sh tools/run-guest.sh "$image" 30 "$FX/guest" "$@"
EOF
chmod +x "$T/guest"
export FX
for how in menu activity both; do
  for result in ok fail; do
    [ "$how-$result" != both-fail ] || continue
    name=commit-$how-$result
    f=$T/$name/files
    sd=$f/save
    mkdir -p "$sd/savedata"
    cp "$FX/f_fs_save_go.elf" "$f/commit.elf"
    SYNC=5
    if [ "$how" = both ]; then
      # Delay the first sync on each writer thread. The app supplies go.bin after the state.
      SYNC=1
    else
      printf 'go\n' >"$sd/savedata/go.bin"
    fi
    printf 'kept\n' >"$sd/savedata/read.bin"
    ERROR=
    if [ "$result" = fail ]; then ERROR=:error=EIO; fi
    SYNC=$SYNC ERROR=$ERROR timeout 45 "$APP" "$name" "$T" "$T/guest"
    grep -aqx 'debug: committed' "$f/guest.log"
    if [ "$result" = fail ]; then
      grep -aq '^guest: STOP ControlArchive commit of frame ' "$f/guest.log"
      ! grep -aq '^guest: END ' "$f/guest.log" || exit 1
    else
      grep -aq '^guest: END the app asked to stop' "$f/guest.log"
    fi
    sh tools/run-guest.sh "$FX/smoke.elf" 30 "$FX/guest" --save-dir "$sd" >"$f/next.log" 2>&1
    python3 - "$sd" "$result" <<'PY'
from pathlib import Path
import sys
sd = Path(sys.argv[1])
expected = {"go.bin": b"go\n", "read.bin": b"kept\n"}
if sys.argv[2] == "ok":
    expected["new.bin"] = bytes(range(0x40, 0x50))
assert list(sd.iterdir()) == [sd / "savedata"]
assert {p.name: p.read_bytes() for p in (sd / "savedata").iterdir()} == expected
PY
  done
done
echo "SAVE-QUIT: PASS menu and activity waited for the commit and reported a late failure"
