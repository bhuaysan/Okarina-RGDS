# ROADMAP item 111 (b), docs/spikes/S23-full-panel-top.md: --lever 8 (kLeverPanel, runtime/guest/
# main.cpp panel_patch) makes the game's camera store 0.8 times its perspective's vertical scale:
# the top's view covers 1.25 times more along the screen's vertical axis, horizontally the same.
# The title's opening is run without and with the lever and recorded (--capture). In each recording
# every float uniform upload of c0-c3 (the vertex shader's projection, GPUREG_VSH_FLOATUNIFORM_INDEX
# and _DATA, the LIST records' command words) is read: a perspective one (c3 = 0 0 -1 0) has the
# turned frustum's c0 = (0, sy, 0, 0) and c1 = (-sx, 0, 0, 0) (the 3DS screen is turned); sy / sx
# is 5/3 in every plain upload and 4/3 in every lever one, sx is the same at each upload, and the
# orthographic uploads (c3 = 0 0 0 1, the 2D: HUD, text, fades) are the same in both. The game's
# own course is unchanged: the bottom screen's picture (pica-replay digest) is the same at every
# frame, and the lever run's own lines are the plain run's and "guest: lever panel".
# Counts and ratios only, never pixels or bytes (AGENTS.md section 1).
# expect: panel-lever: 240 VBlanks; perspective uploads plain 5/3, lever 4/3 (sx the same), each run the same count; orthographic uploads the same; every bottom picture the same
[ -f "$ELF" ] || { echo "skip no code.elf at $ELF"; exit 0; }
[ -f "${ROM%:*:*}" ] || { echo "skip no ROM at ${ROM%:*:*}"; exit 0; }
REPLAY=$(dirname "$(dirname "$GUEST")")/pica-replay
[ -x "$REPLAY" ] || { echo "skip no pica-replay at $REPLAY"; exit 0; }
for side in plain lever; do
  extra=""; [ "$side" = lever ] && extra="--lever 8"
  mkdir -p "$OUT/$side-save"
  rc=0
  # shellcheck disable=SC2086
  sh tools/run-guest.sh "$ELF" 120 "$GUEST" --romfs "$ROM" --save-dir "$OUT/$side-save" \
    --frames 240 --capture "$OUT/$side-cap" $extra >"$OUT/$side.log" 2>&1 || rc=$?
  [ "$rc" -eq 4 ] || { echo "$side run: exit $rc"; tail -n 2 "$OUT/$side.log"; exit 1; }
  "$REPLAY" digest "$OUT/$side-cap" >"$OUT/$side.dig" 2>&1 || { echo "$side replay failed"; tail -n 2 "$OUT/$side.dig"; exit 1; }
done
own() { grep -v -e '^svc ' -e '^dsp: ' -e '^guest: capture ' -e '^guest: lever panel$' "$1"; }
if [ "$(own "$OUT/lever.log")" != "$(own "$OUT/plain.log")" ] || ! grep -q '^guest: lever panel$' "$OUT/lever.log"; then
  echo "the lever run's own lines are not the plain run's"; exit 1
fi
rc=0
python3 - "$OUT" <<'PY' || rc=$?
import struct, sys
out = sys.argv[1]

def f24(v):
    # float1.7.16 (GPU_Internal Registers - 3dbrew, "Shader registers"): sign, exponent bias 63
    if v & 0x7FFFFF == 0:
        return 0.0
    s, e, m = v >> 23, (v >> 16) & 0x7F, v & 0xFFFF
    return (-1.0 if s else 1.0) * (1.0 + m / 65536.0) * 2.0 ** (e - 63)

def uploads(cap):
    """Each c0-c3 upload the lists make, as the 4x4 rows written by one run of uniform writes
    that starts at c0 (the projection is written whole, c0 to c3, in the game's lists)."""
    d = open(f"{cap}/capture.bin", "rb").read()
    at, found = 16, []
    while at + 16 <= len(d):
        magic, _, size, n = struct.unpack_from("<4I", d, at)
        assert magic == 0x4D415246, "not a frame record"
        r = at + 16
        for _ in range(n):
            typ, rsize = struct.unpack_from("<2I", d, r)
            if typ == 2:  # LIST: u32 address, u32 size, the words
                _, lsize = struct.unpack_from("<2I", d, r + 8)
                words = struct.unpack_from(f"<{lsize // 4}I", d, r + 16)
                found += parse(words)
            r += rsize
        at += size
    return found

def parse(w):
    # GPU command stream (GPU_Internal Registers - 3dbrew): a parameter, then a header with the
    # id (bits 0-15), mask (16-19), extra count (20-27) and consecutive (31); padded to 8 bytes.
    res, i, index, f32, pend, cur = [], 0, None, False, [], {}
    while i + 1 < len(w):
        param, hdr = w[i], w[i + 1]
        rid, extra, consec = hdr & 0xFFFF, (hdr >> 20) & 0xFF, hdr >> 31
        params = [param] + list(w[i + 2:i + 2 + extra])
        for k, p in enumerate(params):
            reg = rid + k if consec else rid
            if reg == 0x2C0:
                index, f32, pend = p & 0xFF, bool(p >> 31), []
            elif 0x2C1 <= reg <= 0x2C8 and index is not None:
                pend.append(p)
                if len(pend) == (4 if f32 else 3):
                    if f32:
                        v = [struct.unpack("<f", struct.pack("<I", x))[0] for x in pend]
                        x, y, z, ww = v[3], v[2], v[1], v[0]
                    else:
                        a, b, c = pend
                        ww, z = f24(a >> 8), f24(((a & 0xFF) << 16) | (b >> 16))
                        y, x = f24(((b & 0xFFFF) << 8) | (c >> 24)), f24(c & 0xFFFFFF)
                    if index == 0:
                        cur = {}
                    if index <= 3:
                        cur[index] = (x, y, z, ww)
                        if index == 3 and len(cur) == 4:
                            res.append(dict(cur))
                    index, pend = index + 1, []
        i += 2 + extra + (extra & 1)
    return res

def kinds(ups):
    persp, ortho, other = [], [], []
    for u in ups:
        c0, c1, c3 = u[0], u[1], u[3]
        if c3 == (0.0, 0.0, -1.0, 0.0) and c0[0] == 0 and c0[2] == 0 and c0[3] == 0 and c1[1:] == (0.0, 0.0, 0.0):
            persp.append((c0[1], -c1[0]))
        elif c3 == (0.0, 0.0, 0.0, 1.0):
            ortho.append(tuple(u[k] for k in range(4)))
        else:
            other.append(tuple(u[k] for k in range(4)))
    return persp, ortho, other

pp, po, px = kinds(uploads(f"{out}/plain-cap"))
lp, lo, lx = kinds(uploads(f"{out}/lever-cap"))
bad = []
if not pp or len(pp) != len(lp):
    bad.append(f"perspective uploads: plain {len(pp)}, lever {len(lp)}")
if sorted(px) != sorted(lx):
    bad.append("the uploads of another kind differ")
if any(abs(sy / sx - 5 / 3) > 1e-3 for sy, sx in pp):
    bad.append("a plain perspective upload is not 5/3")
if any(abs(sy / sx - 4 / 3) > 1e-3 for sy, sx in lp):
    bad.append("a lever perspective upload is not 4/3")
if any(abs(a[1] - b[1]) > 1e-4 * abs(a[1]) for a, b in zip(pp, lp)):
    bad.append("the horizontal scale sx differs between the runs")
if sorted(po) != sorted(lo):
    bad.append("the orthographic uploads differ")
def screens(path):
    return [l.split() for l in open(path) if l.startswith("frame ")]
ps, ls = screens(f"{out}/plain.dig"), screens(f"{out}/lever.dig")
if len(ps) != len(ls) or any(a[1] != b[1] or a[5] != b[5] for a, b in zip(ps, ls)):
    bad.append("a bottom picture differs")
for b in bad:
    print(b)
print(f"uploads: perspective {len(pp)} / {len(lp)}, orthographic {len(po)} / {len(lo)}, other {len(px)} / {len(lx)}; "
      f"frames compared {len(ps)}", file=sys.stderr)
sys.exit(1 if bad else 0)
PY
rm -rf "$OUT/plain-cap" "$OUT/lever-cap"   # recordings: about 40 MB each
[ "$rc" -eq 0 ] || exit 1
echo "panel-lever: 240 VBlanks; perspective uploads plain 5/3, lever 4/3 (sx the same), each run the same count; orthographic uploads the same; every bottom picture the same"
