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
# The packaged RomFS check (ROADMAP item 138): from its comment to the closing brace of its `if`.
awk '/ROADMAP item 138, the packaged RomFS/ {on=1} on {print} on && /^  }$/ {exit}' "$SRC" >"$OUT/apk.inc"
for f in plain_name check apk; do
  [ -s "$OUT/$f.inc" ] || { echo "EXTRAS CHECK: FAIL cannot cut $f out of $SRC"; exit 1; }
done
grep -q 'return nullptr;' "$OUT/apk.inc" || { echo "EXTRAS CHECK: FAIL the cut apk check has no refusal"; exit 1; }
grep -q 'return nullptr;' "$OUT/check.inc" || { echo "EXTRAS CHECK: FAIL the cut check has no refusal"; exit 1; }

cat >"$OUT/extras.cpp" <<'CPP'
#include <cstdio>
#include <cstring>
#define LOG(...) ((void)0)
struct Options {
  char files[1024]; char image[256], romfs[256], save[256], input[256], state[64];
  char apk_romfs[1300], source[1024];
};
#include "apk_romfs.h"
#include "plain_name.inc"
// The cut check returns nullptr to refuse; any other pointer means accepted.
static void* accepts(const Options& g_opt) {
#include "check.inc"
  return const_cast<Options*>(&g_opt);
}
static void* accepts_apk(const Options& g_opt) {
#include "apk.inc"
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
  // The packaged RomFS (item 138): the path is exactly the app's own sourceDir, and no romfs extra
  // beside it. Only the spec and the source come from Main.java; an extra can never set them.
  struct A { const char *apk_romfs, *source, *romfs; bool ok; };
  const char* const src = "/data/app/~~k==/dev.oot3dnative.game-v==/base.apk";
  const A apk_cases[] = {
      {"", "", "", true},                                              // no packaged game
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:1048576:2048", src, "", true},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:0:7", src, "", true},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:12:7", src, "oot3d.cci:1:2", false},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/other.apk:1:2", src, "", false},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk.x:1:2", src, "", false},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.ap:1:2", src, "", false},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/../base.apk:1:2", src, "", false},
      {"/data/local/tmp/oot3ds/oot3d.cci:1:2", src, "", false},
      {"oot3d.cci:1:2", src, "", false},                               // a plain name is not the APK
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk", src, "", false},  // no numbers
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:1", src, "", false},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:1:0", src, "", false},  // size 0
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:0x10:2", src, "", false},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:1:2:3", src, "", false},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:1:2 ", src, "", false},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:-1:2", src, "", false},
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:1:2", "", "", false},   // no sourceDir
      {"/data/app/~~k==/dev.oot3dnative.game-v==/base.apk:1:2", "relative/base.apk", "", false},
  };
  for (const A& c : apk_cases) {
    Options o = {};
    snprintf(o.apk_romfs, sizeof o.apk_romfs, "%s", c.apk_romfs);
    snprintf(o.source, sizeof o.source, "%s", c.source);
    snprintf(o.romfs, sizeof o.romfs, "%s", c.romfs);
    const bool got = accepts_apk(o) != nullptr;
    ++n;
    if (got != c.ok) {
      printf("FAIL packaged romfs \"%s\" source \"%s\" romfs \"%s\": app %s, want %s\n",
             c.apk_romfs, c.source, c.romfs, got ? "accepts" : "refuses", c.ok ? "accept" : "refuse");
      ++bad;
    }
  }
  if (bad != 0) return 1;
  printf("EXTRAS CHECK: PASS %d cases\n", n);
  return 0;
}
CPP
c++ -std=c++20 -Wall -Wextra -Werror -I "$OUT" -I app/jni -o "$OUT/extras" "$OUT/extras.cpp" ||
  { echo "EXTRAS CHECK: FAIL the cut code does not compile"; exit 1; }
"$OUT/extras"
