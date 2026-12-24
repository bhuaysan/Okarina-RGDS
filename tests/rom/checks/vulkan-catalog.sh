# us-only: The Plus Vulkan template tables belong to USA Rev 1.
# expect: Vulkan catalogue: all 3644 pipeline keys match the host in order
set -eu
file=${ROM%:*:*}
build=${BUILD:-build}
if [ ! -f "$file" ]; then echo "skip no ROM at $file"; exit 0; fi
if [ ! -f "$ELF" ]; then echo "skip no imported image at $ELF"; exit 0; fi
python3 tools/linux/vulkan/rom-recipes.py "$file" "$OUT" --build "$build" --code "$ELF"
"${CXX:-c++}" -std=c++20 -O2 -Wall -Wextra -Werror -DLIVE_CATALOG -DPLUS_VULKAN \
  -Itools/linux/vulkan -Iruntime/pica -Iruntime/pica/replay tests/rom/vulkan-catalog.cpp \
  tools/linux/vulkan/live-catalog.cpp runtime/pica/replay/shaderlist.cpp "$build/libpica.a" -o "$OUT/check"
OKARINA_ROMFS="$ROM" XDG_CACHE_HOME="$(dirname "$ELF")" "$OUT/check" >"$OUT/device.txt"
OKARINA_ROMFS="$ROM" XDG_CACHE_HOME="$(dirname "$ELF")" "$OUT/check" float >"$OUT/float.txt"
python3 - "$OUT" <<'PY'
import json
from pathlib import Path
import sys
root = Path(sys.argv[1])
expected = json.loads((root / 'catalog.json').read_text())
actual = [line.split() for line in (root / 'device.txt').read_text().splitlines()]
for index, (row, (state, packed, key)) in enumerate(zip(actual, expected, strict=True)):
    if row != [*map(str, state), str(packed), key]:
        raise SystemExit(f'pipeline {index}: {row} differs from {expected[index]}')
expanded = [line.split() for line in (root / 'float.txt').read_text().splitlines()]
unique = {(*map(str, state), '0', key) for state, _, key in expected}
if len(expanded) != len(unique) or set(map(tuple, expanded)) != unique:
    raise SystemExit('float-only vertex input must prepare each state and shader once')
print(f'Vulkan catalogue: all {len(actual)} pipeline keys match the host in order')
PY
