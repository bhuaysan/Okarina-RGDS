# The title's screens change only by DisplayTransfer, on every second frame (round 115, ledger
# A359; the app's skip rule 4, app/jni/app.cpp, and replay.h session_screen_changes rest on it):
# a fresh recording of frames 0-1200 (--frames 1200), and in frames 1000-1200 the frames that hold a
# DisplayTransfer (GX 3), whether each is two after the one before, the MEMORY records that
# overlap a framebuffer the screens show, and the colour buffers (PICA register 0x11D) any list
# sets that lie inside one. Counts and frame numbers only. Runs the guest for 1200 frames.
# expect: screens: frames 1000-1200: 101 with a DisplayTransfer, every second frame; MEMORY records into a screen 0, colour buffers in a screen 0
rm -rf "$OUT/save" "$OUT/cap"; mkdir -p "$OUT/save"
rc=0
sh tools/run-guest.sh "$ELF" 300 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save" --frames 1200 \
  --capture "$OUT/cap" >"$OUT/run.txt" 2>&1 || rc=$?
if [ "$rc" -ne 4 ]; then
  echo "the 1200-frame recording ended with exit $rc: $(grep -a '^guest: ' "$OUT/run.txt" | tail -n 1)"
  exit 1
fi
line=$(python3 - "$OUT/cap" 1000 <<'EOF'
import struct, sys
d, first = sys.argv[1], int(sys.argv[2])
idx = open(d + "/index.bin", "rb").read()
cap = open(d + "/capture.bin", "rb")
n = (len(idx) - 16) // 16
def phys(a):  # replay.cpp physical(): VRAM at 0x1F000000, the linear heap at 0x14000000
    return a - 0x1F000000 + 0x18000000 if a >= 0x1F000000 else a - 0x14000000 + 0x20000000
shown = [None, None]          # the screens' framebuffers (virtual start, bytes) as last loaded
dt_frames, into, cb_in = [], 0, 0
for k in range(n):
    _, size, off = struct.unpack_from("<IIQ", idx, 16 + 16 * k)
    cap.seek(off); rec = cap.read(size)
    p, dt, expect_fb = 16, False, False
    for _ in range(struct.unpack_from("<I", rec, 12)[0]):
        t, rs = struct.unpack_from("<II", rec, p)
        if t == 1 and struct.unpack_from("<I", rec, p + 8)[0] & 0xFF == 3:
            dt = expect_fb = True
        elif t == 4 and expect_fb:  # the FBINFO a DisplayTransfer causes (replay.cpp load_screens)
            expect_fb = False
            for i, rows in ((0, 400), (1, 320)):
                b = rec[p + 8 + 0x40 * i:p + 8 + 0x40 * (i + 1)]
                shown[i] = (struct.unpack_from("<I", b, 4 + 0x1C * b[0] + 4)[0], 0x2D0 * rows)
        elif t == 3 and k >= first:
            a, s = struct.unpack_from("<II", rec, p + 8)
            into += sum(1 for v in shown if v and a < v[0] + v[1] and v[0] < a + s)
        elif t == 2 and k >= first:
            w = struct.unpack_from("<%dI" % (struct.unpack_from("<I", rec, p + 12)[0] // 4), rec, p + 16)
            i = 0
            while i + 1 < len(w):  # "Command Header" (GPU_Internal Registers - 3dbrew.html)
                hdr = w[i + 1]; reg, cnt, seq = hdr & 0xFFFF, (hdr >> 20) & 0xFF, hdr >> 31
                for j, v in enumerate([w[i]] + list(w[i + 2:i + 2 + cnt])):
                    if (reg + j if seq else reg) == 0x11D:
                        cb_in += sum(1 for s in shown if s and phys(s[0]) <= v << 3 < phys(s[0]) + s[1])
                i += 2 + cnt + (cnt & 1)
        p += rs
    if dt and k >= first:
        dt_frames.append(k)
even = all(b - a == 2 for a, b in zip(dt_frames, dt_frames[1:]))
print("screens: frames %d-%d: %d with a DisplayTransfer, %s; MEMORY records into a screen %d, "
      "colour buffers in a screen %d" % (first, n - 1, len(dt_frames),
      "every second frame" if even else "not every second frame", into, cb_in))
EOF
)
rm -rf "$OUT/cap"  # about 200 MB of the game's frames
echo "$line"
