#!/bin/sh
# Host test of the app's extras checks (app/jni/app.cpp, round 092, ROADMAP item 73; the input
# script, round 094; the state, ROADMAP item 131): the names the intent gives (Main.java --es
# image / romfs / save / input / state)
# must be plain file names of the app's files directory. The device runs this code only inside
# the app; here the very text of `plain_name` and of the check in the app's run function is cut
# out of app.cpp (no copy to drift) and compiled for the host, so a bad extra the app would accept
# fails this test.
# Usage: sh tests/app/check-extras.sh <scratch dir>      Prints "EXTRAS CHECK: PASS <n> cases".
set -eu
cd "$(dirname "$0")/../.."
OUT=${1:?usage: check-extras.sh <scratch dir>}
mkdir -p "$OUT"
SRC=${APP_CPP:-app/jni/app.cpp}

# plain_name: from its signature to the first closing brace at column 0.
awk '/^bool plain_name\(/ {on=1} on {print} on && /^}/ {exit}' "$SRC" >"$OUT/plain_name.inc"
# The check: from the colon search to the closing brace of the `if` that refuses.
awk '/const char\* colon = strchr\(g_opt\.romfs/ {on=1} on {print} on && /^  }$/ {exit}' "$SRC" >"$OUT/check.inc"
for f in plain_name check; do
  [ -s "$OUT/$f.inc" ] || { echo "EXTRAS CHECK: FAIL cannot cut $f out of $SRC"; exit 1; }
done
grep -q 'return nullptr;' "$OUT/check.inc" || { echo "EXTRAS CHECK: FAIL the cut check has no refusal"; exit 1; }

cat >"$OUT/extras.cpp" <<'CPP'
#include <cstdio>
#include <cstring>
#define LOG(...) ((void)0)
struct Options { char files[1024]; char image[256], romfs[256], save[256], input[256], state[64]; };
#include "plain_name.inc"
// The cut check returns nullptr to refuse; any other pointer means accepted.
static void* accepts(const Options& g_opt) {
#include "check.inc"
  return const_cast<Options*>(&g_opt);
}
int main() {
  struct C { const char *image, *romfs, *save; bool ok; const char* input = ""; const char* state = ""; };
  const C cases[] = {
      // accepted: the synthetic run, the device run, a fresh save name
      {"", "", "save", true},
      {"code.elf", "oot3d.cci:0x2fd800:0x1c00c3f0", "run-1", true},
      {"code.elf", "", "save", true},
      {"a.b", "x:1:2", "..x", true},  // dots inside a name are fine
      // image
      {"../code.elf", "", "save", false}, {"/data/x", "", "save", false},
      {"sub/code.elf", "", "save", false}, {".", "", "save", false}, {"..", "", "save", false},
      // romfs: the name before the first ':' is checked, a missing ':' is refused
      {"", "oot3d.cci", "save", false}, {"", ":0x1:0x2", "save", false},
      {"", "../oot3d.cci:1:2", "save", false}, {"", "sub/oot3d.cci:1:2", "save", false},
      {"", "..:1:2", "save", false}, {"", ".:1:2", "save", false}, {"", "/abs:1:2", "save", false},
      // save: never empty, never a path
      {"", "", "", false}, {"", "", ".", false}, {"", "", "..", false}, {"", "", "a/b", false},
      {"", "", "/abs", false}, {"", "", "../up", false},
      // input (round 094): optional; when given, a plain name like the others
      {"", "", "save", true, "walk.input"}, {"code.elf", "oot3d.cci:1:2", "run-1", true, "a..b"},
      {"", "", "save", false, "../walk.input"}, {"", "", "save", false, "/data/x"},
      {"", "", "save", false, "sub/walk.input"}, {"", "", "save", false, "."},
      {"", "", "save", false, ".."}, {"", "", "save", false, "walk.input/"},
      // state (item 131): optional; when given, a plain name (states/<name>)
      {"code.elf", "oot3d.cci:1:2", "owner", true, "", "quick"},
      {"", "", "save", false, "", "../quick"}, {"", "", "save", false, "", "a/b"},
      {"", "", "save", false, "", "."}, {"", "", "save", false, "", ".."},
      {"", "", "save", false, "", "/data/x"},
  };
  int bad = 0, n = 0;
  for (const C& c : cases) {
    Options o = {};
    snprintf(o.files, sizeof o.files, "/files");
    snprintf(o.image, sizeof o.image, "%s", c.image);
    snprintf(o.romfs, sizeof o.romfs, "%s", c.romfs);
    snprintf(o.save, sizeof o.save, "%s", c.save);
    snprintf(o.input, sizeof o.input, "%s", c.input);
    snprintf(o.state, sizeof o.state, "%s", c.state);
    const bool got = accepts(o) != nullptr;
    ++n;
    if (got != c.ok) {
      printf("FAIL image \"%s\" romfs \"%s\" save \"%s\" input \"%s\" state \"%s\": app %s, want %s\n",
             c.image, c.romfs, c.save, c.input, c.state,
             got ? "accepts" : "refuses", c.ok ? "accept" : "refuse");
      ++bad;
    }
  }
  if (bad != 0) return 1;
  printf("EXTRAS CHECK: PASS %d cases\n", n);
  return 0;
}
CPP
c++ -std=c++20 -Wall -Wextra -Werror -I "$OUT" -o "$OUT/extras" "$OUT/extras.cpp" ||
  { echo "EXTRAS CHECK: FAIL the cut code does not compile"; exit 1; }
"$OUT/extras"
