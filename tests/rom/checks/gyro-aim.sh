# Aiming by motion, "90 in = 90 out" (ROADMAP item 128, D42): the real program at the title with
# the input script's gyroscope turns - exactly 90 degrees of yaw slowly (60 frames of 98304,
# 2^-16 degree, from frame 300), then exactly 440 degrees of yaw fast (20 frames of 22 degrees,
# past one entry's cap of about 20, from 380), then exactly 30 degrees of pitch, the far edge up
# (60 frames of 32768, from 420) - saved at frame 540 and, loaded from that state, again at frame
# 1140 after 600 frames at rest. The game's gyroscope manager, static at 0x0055B240 (spike S26
# section 6, docs/spikes/S26-gyro-reader.md: +4 the pitch and +8 the yaw since its reference, in
# degrees, before the first-person look's own 2.1 and 1.46 scales), read from the states' memory
# pages, must hold yaw 530 and pitch -30 each within one value step (0.01 degree), and the same two
# words bit for bit after the 600 frames at rest (no drift). Pitch -30: the far edge up is word 0
# negative (runtime/hle/ipc_hid.cpp gyro_frame, the owner's RG DS check of 2026-12-04), which the
# game reads as a pitch like the circle pad up when byte 0x00588958+0x3D8 is 0 (S26 section 4).
# The game integrates the ring in its main loop from start-up on, outside first person too (S26
# section 1, 0x00416368 -> 0x00301A30), and its reference is re-taken only on entering first
# person, so the title shows it.
# Then the axes' signs with the device held 44 degrees from flat (gravity in the app's frame about
# (0, 0.69, 0.72)), each from a fresh start (the game's matrix the identity): a left turn of 30
# degrees about the true vertical, player yaw 0.69 x 30 and roll -0.72 x 30 (frames 300-359 of
# 22610 and -23593), and a 30-degree tilt about the forward axis, left side down, player yaw
# -0.72 x 30 and roll -0.69 x 30 (-23593 and -22610). The game reads, at frame 420, yaw 21.697 and
# pitch 3.755 for the turn and yaw -22.549 and pitch -3.756 for the tilt (each within 0.002): its yaw
# of a single-axis turn by t about an axis with yaw part a is atan(a tan t), whatever the roll's
# sign; word 2's sign shows only in the pitch it couples in (with word 2 = -roll it is -3.755 and
# +3.756).
# expect: gyro-aim: yaw 530.00 pitch -30.00 within 0.01 degree; unchanged after 600 frames at rest; turn yaw 21.70 pitch 3.75, tilt yaw -22.55 pitch -3.76
printf '# tests/rom/checks/gyro-aim.sh\n300 none GYRO 98304 0 0\n360 none\n380 none GYRO 1441792 0 0\n400 none\n420 none GYRO 0 32768 0\n480 none\n' >"$OUT/gyro.input"
rm -rf "$OUT/save" "$OUT/save2" "$OUT/s540" "$OUT/s1140"; mkdir -p "$OUT/save" "$OUT/save2"
rc=0
sh tools/run-guest.sh "$ELF" 600 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save" --frames 540 \
  --input-script "$OUT/gyro.input" --state-save-at 540 "$OUT/s540" >"$OUT/run540.txt" 2>&1 || rc=$?
grep -aq '^guest: STATE saved at frame 540 ' "$OUT/run540.txt" || { echo "no state at 540 (exit $rc)"; tail -n 2 "$OUT/run540.txt"; exit 1; }
rc=0
sh tools/run-guest.sh "$ELF" 900 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save2" --frames 1140 \
  --input-script "$OUT/gyro.input" --state-load "$OUT/s540" --state-save-at 1140 "$OUT/s1140" >"$OUT/run1140.txt" 2>&1 || rc=$?
grep -aq '^guest: STATE saved at frame 1140 ' "$OUT/run1140.txt" || { echo "no state at 1140 (exit $rc)"; tail -n 2 "$OUT/run1140.txt"; exit 1; }
for c in "turn 22610 -23593" "tilt -23593 -22610"; do
  set -- $c
  printf '# tests/rom/checks/gyro-aim.sh\n300 none GYRO %s 0 %s\n360 none\n' "$2" "$3" >"$OUT/$1.input"
  rm -rf "$OUT/save-$1" "$OUT/s-$1"; mkdir -p "$OUT/save-$1"
  rc=0
  sh tools/run-guest.sh "$ELF" 600 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save-$1" --frames 420 \
    --input-script "$OUT/$1.input" --state-save-at 420 "$OUT/s-$1" >"$OUT/run-$1.txt" 2>&1 || rc=$?
  grep -aq '^guest: STATE saved at frame 420 ' "$OUT/run-$1.txt" || { echo "no $1 state at 420 (exit $rc)"; tail -n 2 "$OUT/run-$1.txt"; exit 1; }
done
python3 - "$OUT/s540/guest.bin" "$OUT/s1140/guest.bin" "$OUT/s-turn/guest.bin" "$OUT/s-tilt/guest.bin" <<'EOF'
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
t = words(sys.argv[3], 0x0055B244, 2)
s = words(sys.argv[4], 0x0055B244, 2)
tp, ty, sp, sy = f(t[0]), f(t[1]), f(s[0]), f(s[1])
near = lambda x, want, tol: abs(x - want) < tol
if (near(yaw, 530, 0.01) and near(pitch, -30, 0.01) and a == b and near(ty, 21.697, 0.002)
        and near(tp, 3.755, 0.002) and near(sy, -22.549, 0.002) and near(sp, -3.756, 0.002)):
    print("gyro-aim: yaw %.2f pitch %.2f within 0.01 degree; unchanged after 600 frames at rest;"
          " turn yaw %.2f pitch %.2f, tilt yaw %.2f pitch %.2f" % (yaw, pitch, ty, tp, sy, sp))
else:
    print("gyro-aim: yaw %.6f pitch %.6f at 540; yaw %.6f pitch %.6f at 1140; turn yaw %.6f pitch %.6f;"
          " tilt yaw %.6f pitch %.6f" % (yaw, pitch, f(b[1]), f(b[0]), ty, tp, sy, sp))
EOF
rm -rf "$OUT/s540" "$OUT/s1140" "$OUT/save" "$OUT/save2" "$OUT/s-turn" "$OUT/s-tilt" "$OUT/save-turn" "$OUT/save-tilt"
