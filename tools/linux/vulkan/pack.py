"""Pack upper frames and optionally include lower materials and textures."""
from pathlib import Path
import struct
import sys

dual = sys.argv[1:] == ['dual']
if sys.argv[1:] and not dual:
    raise SystemExit('usage: pack.py [dual]')

folder = Path("build/vk/sequence")
textures = {}
states = {}
assets = bytearray()
frames = 180
first = 9900
maximum = 0


def append(blob, payload, align):
    blob.extend(bytes(-len(blob) % align))
    offset = len(blob)
    blob.extend(payload)
    return offset


def capture(directory, stream=None):
    global maximum
    for frame in range(first, first + frames):
        if directory.name == "lower" and frame % 2 == 0:
            continue
        raw = (directory / f"{frame}.bin").read_bytes()
        k, n, nt, size = struct.unpack_from("<4i", raw)
        if k != frame or size != len(raw) - 60432 or not 0 < n <= 640 or not 0 <= nt <= 256:
            raise ValueError(f"invalid capture for frame {frame}")
        src = memoryview(raw)[60432:]
        units = []
        for i in range(nt):
            params = struct.unpack_from("<9i", raw, 51216 + 36 * i)
            w, h, *_, hi, off = params
            length = sum((w >> j) * (h >> j) * 4 for j in range(hi + 1))
            payload = bytes(src[off:off+length])
            key = params[:-1], payload
            if key not in textures:
                textures[key] = len(textures), append(assets, payload, 4)
            units.append(textures[key][0])
        records = bytearray()
        # One contiguous uniform range, followed by this frame's raw streams.
        blob = bytearray(n * 3072)
        for i in range(n):
            draw = struct.unpack_from("<20i", raw, 16 + 80 * i)
            key = draw[:13] + tuple(units[t] if t >= 0 else -1 for t in draw[13:16])
            state = states.setdefault(key, len(states))
            if stream is None:
                continue
            v, idx, count, u = draw[16:]
            blob[i*3072:(i+1)*3072] = src[u:u+3072]
            indices = src[idx:idx+2*count]
            length = (1 + max(indices.cast("H"))) * 128
            index = append(blob, indices, 2)
            vertex = append(blob, src[v:v+length], 16)
            records.extend(struct.pack("<5i", state, vertex, index, count, length))
        maximum = max(maximum, len(blob))
        if stream is None:
            continue
        stream.write(struct.pack("<3i", frame, n, len(blob)))
        stream.write(records)
        stream.write(blob)


if dual:
    # The two lower programs in this capture also occur in the upper pass.
    # Require identical source before sharing compiled shaders and guards.
    lower = folder.parent / "lower"
    for path in [*lower.glob("*.vert"), *lower.glob("*.frag")]:
        if path.read_bytes() != (folder / path.name).read_bytes():
            raise ValueError(f"unmatched lower program {path}")
    capture(folder)
    capture(lower)
else:
    with (folder / "frames.dat").open("wb") as stream:
        capture(folder, stream)

with (folder / ("dual.dat" if dual else "assets.dat")).open("wb") as out:
    out.write(struct.pack("<6i", first, frames, len(states), len(textures), len(assets), maximum))
    for key in states:
        out.write(struct.pack("<16i", *key))
    for (params, _), (_, offset) in textures.items():
        out.write(struct.pack("<9i", *params, offset))
    out.write(assets)
print(frames, "frames,", len(states), "state combinations,", len(textures), "textures")
