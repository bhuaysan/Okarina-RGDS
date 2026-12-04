# Aiming by motion from any start pose (ROADMAP item 133): the gravity reaches the game at all
# times. The real program at the title with the input script's gravity of a device held 44 degrees
# from flat, (0, 356, 368) in the boundary's units (boundary.h, "Motion": 512 a g, x right, y up the
# lower screen, z out of it; the accelerometer's sense), from frame 1 on, saved at frame 900; then,
# loaded from that state with the gravity unchanged, a left turn of exactly 30 degrees about that
# true vertical (60 frames from 900 of player yaw 23571 and roll 22763, 2^-16 degree a frame:
# yaw = 30 cos 44, roll = 30 sin 44, the turn's axis the gravity's), saved at frame 1000.
# The game's gyroscope reader starts at the identity, its "up" the lower panel's normal; its
# accelerometer correction (0x004367DC, runtime/hle/ipc_hid.cpp accel_frame) must turn its
# direction matrix (reader +0x7F8, the reader at the manager 0x0055B240 +0; spike S26 sections 5
# and 6) until the fed gravity, in the gyroscope's body axes (word 0 = +x, 1 = -z, 2 = -y) and
# read through the matrix, is the game's world down (0, -1, 0): within 0.001 at frame 900
# (from 0.72 off, 44 degrees, at the start). The turn then reads as the game's yaw: the manager's
# yaw (+8) moves by 30 and its pitch (+4) by 0, each within 0.05 degree. Without the gravity the
# matrix stays the identity and the same turn reads yaw 22.55 (atan(cos 44 tan 30)) and a pitch.
# The log names the gravity once, at frame 1; the loaded run, whose next GRAV line comes at 960,
# names none: the gravity held at the save is held after the load (ipc_hid.cpp,
# script_held_gravity).
# expect: gravity-aim: down within 0.001 at frame 900; the turn about it yaw +30 pitch 0 within 0.05 degree
printf '# tests/rom/checks/gravity-aim.sh\n1 none GRAV 0 356 368\n900 none GYRO 23571 0 22763 GRAV 0 356 368\n960 none GRAV 0 356 368\n' >"$OUT/grav.input"
rm -rf "$OUT/save" "$OUT/save2" "$OUT/s900" "$OUT/s1000"; mkdir -p "$OUT/save" "$OUT/save2"
rc=0
sh tools/run-guest.sh "$ELF" 600 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save" --frames 900 \
  --input-script "$OUT/grav.input" --state-save-at 900 "$OUT/s900" >"$OUT/run900.txt" 2>&1 || rc=$?
grep -aq '^guest: STATE saved at frame 900 ' "$OUT/run900.txt" || { echo "no state at 900 (exit $rc)"; tail -n 2 "$OUT/run900.txt"; exit 1; }
rc=0
sh tools/run-guest.sh "$ELF" 600 "$GUEST" --romfs "$ROM" --save-dir "$OUT/save2" --frames 1000 \
  --input-script "$OUT/grav.input" --state-load "$OUT/s900" --state-save-at 1000 "$OUT/s1000" >"$OUT/run1000.txt" 2>&1 || rc=$?
grep -aq '^guest: STATE saved at frame 1000 ' "$OUT/run1000.txt" || { echo "no state at 1000 (exit $rc)"; tail -n 2 "$OUT/run1000.txt"; exit 1; }
g1=$(grep -a '^guest: input frame [0-9]* gravity ' "$OUT/run900.txt" | tr '\n' '|')
g2=$(grep -ac '^guest: input frame [0-9]* gravity ' "$OUT/run1000.txt" || true)
[ "$g1" = "guest: input frame 1 gravity 0 356 368|" ] && [ "$g2" -eq 0 ] ||
  { echo "gravity log lines: [$g1] before the save, $g2 after the load"; exit 1; }
python3 - "$OUT/s900/guest.bin" "$OUT/s1000/guest.bin" <<'EOF'
import math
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
a = [f(w) for w in words(sys.argv[1], 0x0055B244, 2)]   # +4 pitch, +8 yaw
b = [f(w) for w in words(sys.argv[2], 0x0055B244, 2)]
reader = words(sys.argv[1], 0x0055B240, 1)[0]
d = [f(w) for w in words(sys.argv[1], reader + 0x7F8, 9)]   # rows: the body axes in the world
g = (0, 356, 368)
body = (g[0], -g[2], -g[1])
n = math.sqrt(sum(x * x for x in body))
world = [sum(body[k] / n * d[3 * k + j] for k in range(3)) for j in range(3)]
off = math.sqrt(world[0] ** 2 + (world[1] + 1) ** 2 + world[2] ** 2)
dyaw, dpitch = b[1] - a[1], b[0] - a[0]
if off < 0.001 and abs(dyaw - 30) < 0.05 and abs(dpitch) < 0.05:
    print("gravity-aim: down within 0.001 at frame 900; the turn about it yaw +30 pitch 0 within 0.05 degree")
else:
    print("gravity-aim: down (%.6f %.6f %.6f) off by %.6f at frame 900 (matrix %s); the turn yaw %.6f"
          " pitch %.6f (yaw %.4f -> %.4f, pitch %.4f -> %.4f)"
          % (world[0], world[1], world[2], off, " ".join("%.4f" % x for x in d), dyaw, dpitch,
             a[1], b[1], a[0], b[0]))
EOF
rm -rf "$OUT/s900" "$OUT/s1000" "$OUT/save" "$OUT/save2"
