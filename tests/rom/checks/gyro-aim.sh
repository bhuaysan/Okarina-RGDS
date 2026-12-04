# Aiming by motion, "90 in = 90 out" (ROADMAP item 128, D42; round 210): the real program at the
# title with the input script's gyroscope turns - exactly 90 degrees of yaw (60 frames of 98304,
# 2^-16 degree, from frame 300) and then exactly 30 degrees of pitch (60 frames of 32768, from
# frame 400) - saved at frame 480 and, loaded from that state, again at frame 1080 after 600
# frames at rest. The game's gyroscope manager, static at 0x0055B240 (spike S26 section 6,
# docs/spikes/S26-gyro-reader.md: +4 the pitch and +8 the yaw since its reference, in degrees,
# before the first-person look's own 2.1 and 1.46 scales), read from the states' memory pages,
# must hold yaw 90 and pitch 30 each within one value step (0.01 degree), and the same two words
# bit for bit after the 600 frames at rest (no drift). The game integrates the ring in its main
# loop from start-up on, outside first person too (S26 section 1, 0x00416368 -> 0x00301A30), and
# its reference is re-taken only on entering first person, so the title shows it.
# expect: gyro-aim: yaw 90.00 pitch 30.00 within 0.01 degree; unchanged after 600 frames at rest
printf '# tests/rom/checks/gyro-aim.sh\n300 none GYRO 98304 0 0\n360 none\n400 none GYRO 0 32768 0\n460 none\n' >"$OUT/gyro.input"
rm -rf "$OUT/save" "$OUT/save2" "$OUT/s480" "$OUT/s1080"; mkdir -p "$OUT/save" "$OUT/save2"
rc=0
sh tools/run-guest.sh "$ELF" 600 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save" --frames 480 \
  --input-script "$OUT/gyro.input" --state-save-at 480 "$OUT/s480" >"$OUT/run480.txt" 2>&1 || rc=$?
grep -aq '^guest: STATE saved at frame 480 ' "$OUT/run480.txt" || { echo "no state at 480 (exit $rc)"; tail -n 2 "$OUT/run480.txt"; exit 1; }
rc=0
sh tools/run-guest.sh "$ELF" 900 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save2" --frames 1080 \
  --input-script "$OUT/gyro.input" --state-load "$OUT/s480" --state-save-at 1080 "$OUT/s1080" >"$OUT/run1080.txt" 2>&1 || rc=$?
grep -aq '^guest: STATE saved at frame 1080 ' "$OUT/run1080.txt" || { echo "no state at 1080 (exit $rc)"; tail -n 2 "$OUT/run1080.txt"; exit 1; }
python3 - "$OUT/s480/guest.bin" "$OUT/s1080/guest.bin" <<'EOF'
import struct
import sys


def words(path, addr, count):   # u32 words from the state's PAGES records (type 2); a zero page is not stored
    d = open(path, "rb").read()
    at, out = 24, [0] * count
    while at < len(d):
        t, n = struct.unpack_from("<II", d, at)
        if t == 0:
            break
        if t == 2:
            base = struct.unpack_from("<I", d, at + 8)[0]
            for i in range(count):
                a = addr + 4 * i
                if base <= a < base + n - 4:
                    out[i] = struct.unpack_from("<I", d, at + 12 + a - base)[0]
        at += 8 + n
    return out


f = lambda w: struct.unpack("<f", struct.pack("<I", w))[0]
a = words(sys.argv[1], 0x0055B244, 2)   # +4 pitch, +8 yaw
b = words(sys.argv[2], 0x0055B244, 2)
pitch, yaw = f(a[0]), f(a[1])
if abs(yaw - 90) < 0.01 and abs(pitch - 30) < 0.01 and a == b:
    print("gyro-aim: yaw %.2f pitch %.2f within 0.01 degree; unchanged after 600 frames at rest" % (yaw, pitch))
else:
    print("gyro-aim: yaw %.6f pitch %.6f at 480; yaw %.6f pitch %.6f at 1080" % (yaw, pitch, f(b[1]), f(b[0])))
EOF
rm -rf "$OUT/s480" "$OUT/s1080" "$OUT/save" "$OUT/save2"
