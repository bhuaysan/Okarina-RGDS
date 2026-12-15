# The program list of ROADMAP item 141 (runtime/pica/replay/shaderlist.h, tools/shader-list.cpp)
# on the real RomFS. Facts the ROM shows, each failing when the C++ decode or the list is wrong:
#   words  the C++ walk and decode give every row's register words exactly as
#          tools/material-sweep.py does (both variants, the same order, byte for byte): 22346
#          variants of 11173 materials, none UNDECODED;
#   N      1048 programs: spike S29's 1032 (516 with the fog off and the same 516 with it on, the
#          override variants included), 2 (one combiner, fog off and on) of the six materials
#          whose blend equations stopped before ROADMAP item 137, 14 (fog off and on) of lit
#          materials that read the lighting's secondary colour, which stopped at it before ROADMAP
#          item 136's slice 2 (the count measured, its split not); the 4 count programs of
#          zero_factor() materials (the sweep's MAYBE) are gone since round 238, sources 1 and
#          2 with lighting off being (0, 0, 0, 0) (1052 before; the total measured, its split
#          not);
#   map    a 300-frame --capture of the real program: at every draw the output map and the vertex
#          program's GLSL are the list's (the ASSUMPTIONs on the upload of CmbVShader.shbin in
#          shaderlist.cpp);
#   code   with code.elf's materials (List::add_code: the record groups static initializers copy,
#          the templates of the table at 0x004FA640, of sub_0033AB60 and of sub_002925AC, the
#          record sub_002DA99C builds, seven templates found by their draws and a colour filter
#          of five stages): 1078 programs, 30 of them from 23 code materials (36 templates filled
#          at start, none undecoded). They hold the six
#          combiners of code materials the owner's 9 recordings met that the RomFS's materials do
#          not give (tools/shader-list --capture on their replays, the commit body): the group
#          from 0x004FA528 (3 stages), the one from 0x004FA5A0 (3), the record at 0x004FA618 (1,
#          the title's draw 5606), the template at 0x0051F7B0 (1), sub_002DA99C's record with the
#          operand 0x0302 (1) and the template at 0x005246E0 (2, texture 1, the alpha test on).
#          Those recordings are not in this check; on its 300-frame capture the title's draw 5606
#          is the one program the RomFS's list misses, and with the code's materials none is.
#   seen   each of the 94 programs of app/jni/seen_instanced.h is in the list. One is not: the
#          translation to GLSL changed and the table must be measured again (its comment).
# expect: shader-list: words equal (22346 variants of 11173 materials, undecoded 0); 1048 programs (0 count programs); 300 frames: every draw's output map and vertex GLSL the list's; with code.elf 1078 programs (30 from 23 code materials), the title's code-set program listed, 94 of 94 seen instanced listed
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
# A miss line names register words of the game's material: only its frame and draw are printed.
echo "$cap" | sed 's/^\(miss [0-9a-f]* frame [0-9]* draw [0-9]*\) .*/\1/'
draws=$(echo "$cap" | sed -n 's/.* draws \([0-9]*\);.*/\1/p')
[ "$rc" -eq 0 ] && [ "${draws:-0}" -gt 0 ] || { echo "the capture check: exit $rc"; exit 1; }
frames=$(echo "$cap" | sed -n 's/^capture: frames \([0-9]*\) .*/\1/p')
# The code's materials: the list with code.elf, and the same capture held against it.
"$BUILD/shader-list" "$ROM" --code "$ELF" >"$OUT/code.txt"
code=$(grep '^code: ' "$OUT/code.txt")
echo "$code"
cn=$(sed -n '1s/^shader-list: \([0-9]*\) programs.*/\1/p' "$OUT/code.txt")
cprog=$(echo "$code" | sed -n 's/^code: \([0-9]*\) programs from .*/\1/p')
cm=$(echo "$code" | sed -n 's/.* from \([0-9]*\) code materials.*/\1/p')
[ "$(grep -c '^P ' "$OUT/code.txt")" = "$cn" ] && [ "$cn" -eq $((n + cprog)) ] || { echo "the code's list: $cn programs, not $n + $cprog"; exit 1; }
echo "$code" | grep -q ', undecoded 0$' || { echo "code materials undecoded"; exit 1; }
rc=0
capc=$("$BUILD/shader-list" "$ROM" --code "$ELF" --capture "$OUT/cap") || rc=$?
rm -rf "$OUT/cap"
echo "$capc" | sed 's/^\(miss [0-9a-f]* frame [0-9]* draw [0-9]*\) .*/\1/'
miss=$(echo "$cap" | grep -c '^miss ' || true)
missc=$(echo "$capc" | grep -c '^miss ' || true)
title=$(echo "$cap" | grep '^miss ' | grep -c ' draw 5606 ' || true)
[ "$rc" -eq 0 ] && [ "$miss" -eq 1 ] && [ "$title" -eq 1 ] && [ "$missc" -eq 0 ] ||
  { echo "the capture with code.elf: exit $rc, misses $miss without (the title's: $title), $missc with"; exit 1; }
seen=$(sed -n '/^constexpr uint64_t kSeenInstanced/,/^};/p' app/jni/seen_instanced.h | grep -o '0x[0-9a-f]*' | sed 's/^0x//')
nseen=$(echo "$seen" | wc -l)
held=$(echo "$seen" | while read -r h; do grep "^P $h " "$OUT/code.txt" || true; done | wc -l)
echo "shader-list: words equal ($rows variants of $mats materials, undecoded $undec); $n programs ($k count programs); $((frames - 1)) frames: every draw's output map and vertex GLSL the list's; with code.elf $cn programs ($cprog from $cm code materials), the title's code-set program listed, $held of $nseen seen instanced listed"
