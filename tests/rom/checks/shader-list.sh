# The program list of ROADMAP item 141 (runtime/pica/replay/shaderlist.h, tools/shader-list.cpp)
# on the real RomFS. Facts the ROM shows, each failing when the C++ decode or the list is wrong:
#   words  the C++ walk and decode give every row's register words exactly as
#          tools/material-sweep.py does (both variants, the same order, byte for byte): 22346
#          variants of 11173 materials, none UNDECODED;
#   N      1036 programs: spike S29's 1032 (516 with the fog off and the same 516 with it on, the
#          override variants included) and 4 count programs of zero_factor() materials whose draw
#          the renderer decides by an occlusion count (the sweep's MAYBE);
#   map    a 300-frame --capture of the real program: at every draw the output map and the vertex
#          program's GLSL are the list's (the ASSUMPTIONs on the upload of CmbVShader.shbin in
#          shaderlist.cpp); the fragment programs those draws meet and how many the list holds are
#          printed above the last line, not compared.
# expect: shader-list: words equal (22346 variants of 11173 materials, undecoded 0); 1036 programs (4 count programs); 300 frames: every draw's output map and vertex GLSL the list's
set -eu
ROMFILE=${ROM%:*:*}
BUILD=$(dirname "$(dirname "$ELF")")
if [ ! -f "$ROMFILE" ]; then echo "skip no ROM at $ROMFILE"; exit 0; fi
if [ ! -x "$BUILD/shader-list" ]; then echo "skip no $BUILD/shader-list"; exit 0; fi
py=$(ROM=$ROM BUILD=$BUILD python3 tools/material-sweep.py words "$OUT/py.txt")
"$BUILD/shader-list" "$ROM" --words >"$OUT/cc.txt"
cc=$(tail -n 1 "$OUT/cc.txt")
sed '$d' "$OUT/cc.txt" >"$OUT/cc.rows"
echo "python $py"
echo "c++    $cc"
[ "$py" = "$cc" ] || { echo "the walks differ"; exit 1; }
cmp -s "$OUT/py.txt" "$OUT/cc.rows" || { echo "the words differ: $(cmp "$OUT/py.txt" "$OUT/cc.rows" 2>&1 | head -n 1)"; exit 1; }
rows=$(wc -l <"$OUT/py.txt")
mats=$(echo "$cc" | sed -n 's/.* materials \([0-9]*\) undecoded.*/\1/p')
undec=$(echo "$cc" | sed -n 's/.* undecoded \([0-9]*\) (.*/\1/p')
"$BUILD/shader-list" "$ROM" >"$OUT/list.txt"
head -n 4 "$OUT/list.txt"
n=$(sed -n '1s/^shader-list: \([0-9]*\) programs.*/\1/p' "$OUT/list.txt")
k=$(sed -n '1s/.* programs (\([0-9]*\) count programs).*/\1/p' "$OUT/list.txt")
[ "$(grep -c '^P ' "$OUT/list.txt")" = "$n" ] || { echo "the list prints other than $n programs"; exit 1; }
mkdir -p "$OUT/save"
rc=0
sh tools/run-guest.sh "$ELF" 120 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save" --frames 300 \
  --capture "$OUT/cap" >"$OUT/run.txt" 2>&1 || rc=$?
last=$(grep -a '^guest: ' "$OUT/run.txt" | tail -n 1)
[ "$rc" -eq 4 ] && [ "$last" = "guest: END after 300 frames" ] || { echo "the run: exit $rc, $last"; exit 1; }
rc=0
cap=$("$BUILD/shader-list" "$ROM" --capture "$OUT/cap") || rc=$?
rm -rf "$OUT/cap"
echo "$cap"
draws=$(echo "$cap" | sed -n 's/.* draws \([0-9]*\);.*/\1/p')
[ "$rc" -eq 0 ] && [ "${draws:-0}" -gt 0 ] || { echo "the capture check: exit $rc"; exit 1; }
frames=$(echo "$cap" | sed -n 's/^capture: frames \([0-9]*\) .*/\1/p')
echo "shader-list: words equal ($rows variants of $mats materials, undecoded $undec); $n programs ($k count programs); $((frames - 1)) frames: every draw's output map and vertex GLSL the list's"
