#!/usr/bin/env python3
"""The PC builder (builder/oot3d_builder, frozen as item 138) as the reference for the Java core,
and the synthetic inputs both get (no ROM data).

Usage:
  pyref.py key <dir>                       a key as the PC builder makes it (keys.py)
  pyref.py zips <outdir>                   unsigned zips in the builder's layout (apk.ZipWriter):
      small.zip  section 1 shorter than one 1 MiB chunk
      exact.zip  section 1 exactly two chunks long (a chunk boundary at its end)
      multi.zip  section 1 over three chunks with an odd tail, deflated and stored entries
  pyref.py sign <in.zip> <key dir> <out.apk>   sign.py signs a copy of in.zip
"""
import io
import os
import random
import shutil
import sys
from pathlib import Path

sys.path.insert(0, os.environ.get("BUILDER") or str(Path(__file__).resolve().parents[2] / "builder"))
from oot3d_builder import apk, keys, sign  # noqa: E402

CHUNK = 1 << 20


def write_zip(path, entries):
    with open(path, "w+b") as f:
        w = apk.ZipWriter(f)
        for name, method, data in entries:
            w.add_bytes(name, method, data)
        w.finish()


def zips(out: Path) -> None:
    out.mkdir(parents=True, exist_ok=True)
    rnd = random.Random(263)
    manifest = ("AndroidManifest.xml", apk.DEFLATED, b"synthetic manifest " * 40)
    write_zip(out / "small.zip", [manifest, ("res/raw/a.bin", apk.STORED, b"stored, odd size")])
    # exact: one STORED entry after the manifest, sized so the entries end at 2 MiB. Its local
    # header is 30 bytes + the name + a 4-byte pad block + the pad (apk.ZipWriter._local).
    probe = io.BytesIO()
    apk.ZipWriter(probe).add_bytes(*manifest)
    name = "assets/fill.bin"
    base = probe.tell() + 30 + len(name) + 4
    fill = 2 * CHUNK - (base + (-base) % 4)
    write_zip(out / "exact.zip", [manifest, (name, apk.STORED, rnd.randbytes(fill))])
    blob = rnd.randbytes(3 * CHUNK + 12345)
    write_zip(out / "multi.zip", [manifest, ("classes.dex", apk.DEFLATED, rnd.randbytes(70000)),
                                  ("lib/arm64-v8a/libx.so", apk.STORED, blob[:CHUNK + 5]),
                                  ("assets/blob.bin", apk.STORED, blob)])


def main() -> int:
    cmd = sys.argv[1]
    if cmd == "key":
        keys.load_or_create(Path(sys.argv[2]))
    elif cmd == "zips":
        zips(Path(sys.argv[2]))
    elif cmd == "sign":
        key, cert, _ = keys.load(Path(sys.argv[3]))
        shutil.copyfile(sys.argv[2], sys.argv[4])
        with open(sys.argv[4], "r+b") as f:
            sign.sign_in_place(f, key, cert)
    else:
        print(f"pyref.py: unknown command {cmd}", file=sys.stderr)
        return 2
    return 0


if __name__ == "__main__":
    sys.exit(main())
