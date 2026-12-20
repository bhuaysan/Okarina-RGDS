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
  pyref.py inputs <outdir> <key dir>       the game APK's inputs (see inputs())
  pyref.py build [--deflated-from <apk>] <template> <settings> <code.elf> <rom> <offset> <size> <key dir> <out> [<icon>]
      apk.assemble + sign.sign_in_place, the PC builder's APK from the same inputs; with
      --deflated-from its deflate returns that APK's bytes for the same input (deflated_from())
  pyref.py check <apk> <rom> <offset> <size> <settings> <code.elf> [<icon>]   the APK holds them
  pyref.py pcbuild <java.apk> <rom> <template> <romtool> <key dir> <out>
      the PC builder's whole build (build.build: rom.verify, the icon, romtool elf, assemble,
      sign) of the dump, given java.apk's deflate bytes (deflated_from), its icon's IDAT
      (idat_from) and its settings file's comment line (settings_from), each checked first
"""
import io
import json
import os
import random
import shutil
import struct
import sys
import zipfile
import zlib
from pathlib import Path

sys.path.insert(0, os.environ.get("BUILDER") or str(Path(__file__).resolve().parents[2] / "builder"))
from oot3d_builder import apk, keys, sign  # noqa: E402

CHUNK = 1 << 20
NOTICES = {"assets/licenses/LICENSE": b"fixture GPL", "assets/licenses/THIRD-PARTY.txt": b"fixture notices"}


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


ICON = "res/mipmap-mdpi-v4/ic_launcher.png"
META = {"template": 3, "package": "dev.okarina.game", "versionCode": 1, "icon": ICON}


class _Unseekable(io.RawIOBase):
    """A write-only stream zipfile cannot seek: it then writes data descriptors (flag bit 3)."""

    def __init__(self, f):
        self.f = f

    def writable(self):
        return True

    def write(self, b):
        return self.f.write(b)


def template(path: Path, meta=None, extra=None, descriptors=False) -> None:
    rnd = random.Random(221)
    with open(path, "wb") as raw:
        with zipfile.ZipFile(_Unseekable(raw) if descriptors else raw, "w") as z:
            z.writestr("AndroidManifest.xml", b"\x03\x00\x08\x00synthetic manifest" * 8, zipfile.ZIP_DEFLATED)
            z.writestr("classes.dex", b"dex\n035\0" + rnd.randbytes(5000), zipfile.ZIP_DEFLATED)
            z.writestr("lib/arm64-v8a/libsynthetic.so", rnd.randbytes(3 << 19), zipfile.ZIP_STORED)
            z.writestr("res/raw/odd.bin", b"stored, odd size", zipfile.ZIP_STORED)
            z.writestr(ICON, b"\x89PNG\r\n\x1a\nplaceholder of the synthetic template", zipfile.ZIP_STORED)
            z.writestr("assets/template.json", json.dumps(META if meta is None else meta) + "\n",
                       zipfile.ZIP_DEFLATED)
            for name, data in NOTICES.items():
                z.writestr(name, data, zipfile.ZIP_DEFLATED)
            for name, data, method in extra or ():
                z.writestr(name, data, method)


def inputs(out: Path, key_dir: Path) -> None:
    """The game's inputs: templates (good and refused), settings, a code.elf, a dump with its
    RomFS at an odd offset (range in range.txt as "<offset> <size>"), a launcher icon."""
    out.mkdir(parents=True, exist_ok=True)
    template(out / "template.apk")
    template(out / "template-dd.apk", descriptors=True)
    # The development package a debuggable builder builds (GameTarget.DEVELOPMENT).
    template(out / "template-dev.apk", meta=dict(META, package="dev.okarina.s36game"))
    # The release shell: the template signed (format 3 allows it); its block is never copied.
    template(out / "template-plain.apk")
    key, cert, _ = keys.load(key_dir)
    with open(out / "template-plain.apk", "r+b") as f:
        sign.sign_in_place(f, key, cert)
    (out / "template-plain.apk").rename(out / "template-signed.apk")
    D, S = zipfile.ZIP_DEFLATED, zipfile.ZIP_STORED
    bad = {
        "v2": dict(meta=dict(META, template=2)),
        "pkg": dict(meta=dict(META, package="dev.okarina.app")),
        "noicon": dict(meta=dict(META, icon="res/none.png")),
        "notjson": dict(meta=["template", 3]),
        "game": dict(extra=[("assets/game/romfs.bin", b"x", S)]),
        "metainf": dict(extra=[("META-INF/CERT.RSA", b"x", D)]),
        "settings": dict(extra=[("assets/settings.properties", b"native=1\n", D)]),
        "bzip": dict(extra=[("res/raw/b.bin", b"bzip2 data" * 9, zipfile.ZIP_BZIP2)]),
        "dup": dict(extra=[("res/raw/odd.bin", b"again", S)]),
    }
    import warnings
    with warnings.catch_warnings():
        warnings.simplefilter("ignore")  # zipfile warns about the duplicate name
        for name, kw in bad.items():
            template(out / f"template-{name}.apk", **kw)
    (out / "template-notzip.apk").write_bytes(b"PK\x03\x04 but nothing else" * 4)
    (out / "settings.properties").write_bytes(b"native=2\nlever=24\naudio=1\ngyro=1\n")
    rnd = random.Random(2630)
    words = [b"ldr", b"str", b"bl", b"r0", b"r1", b"sp", b"pc", b"#0x10", b"\n", b" "]
    elf = b"\x7fELF\x01\x01\x01" + b"".join(rnd.choice(words) for _ in range(150000)) + rnd.randbytes(40000)
    (out / "code.elf").write_bytes(elf)
    head, size = 7777, 2 * CHUNK + 12345
    (out / "dump.bin").write_bytes(rnd.randbytes(head) + rnd.randbytes(size) + rnd.randbytes(999))
    (out / "range.txt").write_text(f"{head} {size}\n")
    (out / "icon.png").write_bytes(b"\x89PNG\r\n\x1a\nthe dump's own icon, synthetic")


def deflated_from(other: Path) -> None:
    """Makes apk.py's deflate (zlib.compressobj(9, DEFLATED, -15)) return the compressed bytes
    `other` holds for the same input. DEFLATE output is not fixed across implementations: the
    JDK bundles its own zlib, this host's Python links zlib-ng, Android has its own; so the byte
    comparison gives the reference the core's compressed bytes, after checking that they inflate
    to exactly the bytes the reference compresses."""
    raw = other.read_bytes()
    found = []
    for info in zipfile.ZipFile(other).infolist():
        if info.compress_type == zipfile.ZIP_DEFLATED and info.filename in (apk.SETTINGS_NAME, apk.ELF_NAME):
            n, m = struct.unpack_from("<HH", raw, info.header_offset + 26)
            start = info.header_offset + 30 + n + m
            found.append(raw[start:start + info.compress_size])
    real = zlib.compressobj

    class Substitute:
        def __init__(self, *args):
            if args != (9, zlib.DEFLATED, -15):
                raise SystemExit(f"pyref: apk.py deflates with {args}, not level 9 raw")
            self.data = bytearray()

        def compress(self, b):
            self.data += b
            return b""

        def flush(self):
            for c in found:
                d = zlib.decompressobj(-15)
                if d.decompress(c) + d.flush() == self.data and d.eof and not d.unused_data:
                    return c
            raise SystemExit(f"pyref: {other} holds no deflate stream of this {len(self.data)}-byte input")

    zlib.compressobj = Substitute
    assert real is not Substitute


def _entry(z: zipfile.ZipFile, raw: bytes, name: str) -> bytes:
    info = z.getinfo(name)
    if info.compress_type != zipfile.ZIP_STORED:
        raise SystemExit(f"pyref: {name} is not stored")
    n, m = struct.unpack_from("<HH", raw, info.header_offset + 26)
    start = info.header_offset + 30 + n + m
    return raw[start:start + info.compress_size]


def idat_from(other: Path) -> None:
    """Makes icon.py's zlib.compress(raw, 9) return the IDAT of the launcher icon `other` holds,
    after checking that it inflates to exactly the rows the reference compresses (zlib output
    differs between implementations, see deflated_from)."""
    raw = other.read_bytes()
    z = zipfile.ZipFile(other)
    png = _entry(z, raw, json.loads(z.read("assets/template.json"))["icon"])
    idat, at = b"", 8
    while at + 8 <= len(png):
        n, kind = struct.unpack_from(">I4s", png, at)
        if kind == b"IDAT":
            idat += png[at + 8:at + 8 + n]
        at += 12 + n
    real = zlib.compress

    def substitute(data, level=-1):
        if level != 9:
            raise SystemExit(f"pyref: icon.py compresses at level {level}, not 9")
        if zlib.decompress(idat) != data:
            raise SystemExit("pyref: the core's icon IDAT does not inflate to the reference's rows")
        return idat

    zlib.compress = substitute
    assert real is not substitute


def settings_from(other: Path) -> None:
    """Makes Settings.properties() return `other`'s settings file, after checking that it is the
    reference's but for its first (comment) line, which names the builder that wrote it."""
    from oot3d_builder import settings
    theirs = zipfile.ZipFile(other).read(apk.SETTINGS_NAME)
    real = settings.Settings.properties

    def substitute(self):
        mine = real(self)
        if mine.split(b"\n", 1)[1] != theirs.split(b"\n", 1)[1]:
            raise SystemExit(f"pyref: settings differ: {mine!r} vs {theirs!r}")
        return theirs

    settings.Settings.properties = substitute


def pcbuild(a) -> None:
    other, rom, tpl, romtool, key_dir, out = (Path(x) for x in a[:6])
    deflated_from(other)
    idat_from(other)
    settings_from(other)
    from oot3d_builder import build as pc
    from oot3d_builder.settings import Settings
    pc.build(rom, out, tpl, romtool, Settings(), key_dir, log=lambda m: print("pc: " + m))


def build(a) -> None:
    """apk.assemble + sign.sign_in_place, as build.py does after its checks."""
    if a[0] == "--deflated-from":
        deflated_from(Path(a[1]))
        a = a[2:]
    tpl, settings, elf, rom, off, size, key_dir, out = a[:8]
    icon_png = Path(a[8]).read_bytes() if len(a) > 8 else None
    key, cert, _ = keys.load(Path(key_dir))
    with open(out, "w+b") as f, apk.check_template(Path(tpl)) as tz, open(tpl, "rb") as tf:
        apk.assemble(f, tz, tf, Path(settings).read_bytes(), Path(elf), Path(rom), int(off, 0),
                     int(size, 0), icon_png)
        sign.sign_in_place(f, key, cert)


def check(a) -> int:
    """The built APK holds the inputs: romfs.bin STORED with its data 4-byte aligned and equal to
    the dump's range, code.elf and settings deflated and equal to theirs, the icon when given."""
    out, rom, off, size, settings, elf = a[:6]
    off, size = int(off, 0), int(size, 0)
    raw = Path(out).read_bytes()
    z = zipfile.ZipFile(out)
    bad = [name for name, data in NOTICES.items() if z.read(name) != data]
    r = z.getinfo(apk.ROMFS_NAME)
    n, m = struct.unpack_from("<HH", raw, r.header_offset + 26)
    start = r.header_offset + 30 + n + m
    with open(rom, "rb") as f:
        f.seek(off)
        want = f.read(size)
    if r.compress_type != zipfile.ZIP_STORED or start % 4 or raw[start:start + r.file_size] != want:
        bad.append(f"romfs.bin: method {r.compress_type}, data at {start}, equal {raw[start:start + r.file_size] == want}")
    for name, path in ((apk.ELF_NAME, elf), (apk.SETTINGS_NAME, settings)):
        if z.getinfo(name).compress_type != zipfile.ZIP_DEFLATED or z.read(name) != Path(path).read_bytes():
            bad.append(f"{name} is not its input, deflated")
    if len(a) > 6:
        icon = json.loads(z.read("assets/template.json"))["icon"]
        if z.getinfo(icon).compress_type != zipfile.ZIP_STORED or z.read(icon) != Path(a[6]).read_bytes():
            bad.append(f"{icon} is not the given icon, stored")
    for b in bad:
        print(f"FAIL: {b}")
    if not bad:
        print(f"CHECK: PASS romfs.bin stored at {start} ({start % 4096} into its page)")
    return 1 if bad else 0


def main() -> int:
    cmd = sys.argv[1]
    if cmd == "key":
        keys.load_or_create(Path(sys.argv[2]))
    elif cmd == "zips":
        zips(Path(sys.argv[2]))
    elif cmd == "inputs":
        inputs(Path(sys.argv[2]), Path(sys.argv[3]))
    elif cmd == "build":
        build(sys.argv[2:])
    elif cmd == "pcbuild":
        pcbuild(sys.argv[2:])
    elif cmd == "check":
        return check(sys.argv[2:])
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
