#!/usr/bin/env python3
"""Round 221's falsification of the signer (builder/oot3d_builder/sign.py) and its key (keys.py):
the cases sign_check.py does not reach, on synthetic zips only.

Usage: sign_falsify.py <workdir> [<apksigner> <zipalign>]

- The key's first run raced by several processes (a barrier, then load_or_create on one empty
  directory): exactly one reports it made the key, every one returns the certificate the file
  holds, no temporary file is left (keys.py links, never renames over a key).
- A key file whose certificate belongs to another key is refused (KeyFileError), not used.
- An archive with bytes between its central directory and its end record is refused and left
  byte for byte as it was (sign.py's bound before it writes at the central directory's offset);
  so is an end record whose comment length is not 0 (sign.py's comment check).
- With the SDK: section 1 of exactly 1 MiB and 2 MiB (no partial last chunk), a central directory
  over 2 MiB (section 3 in three chunks) pass apksigner as v2; a zipaligned archive is still
  aligned after signing (nothing before the central directory moves).
Prints one "ok:" line per check and "SIGN FALSIFY: PASS", or "FAIL: ..." lines and exits 1.
"""
import hashlib
import multiprocessing as mp
import os
import shutil
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, os.environ.get("BUILDER") or str(Path(__file__).resolve().parents[2] / "builder"))
from oot3d_builder import keys, sign  # noqa: E402

failed = False
MAN = b"\x03\x00\x08\x00synthetic manifest" * 8
RACERS = 8


def ok(msg):
    print(f"ok:   {msg}")


def fail(msg):
    global failed
    failed = True
    print(f"FAIL: {msg}")


def racer(directory, barrier, out):
    barrier.wait()
    try:
        _, cert, _, made = keys.load_or_create(Path(directory))
        out.put((made, hashlib.sha256(cert).hexdigest()))
    except Exception as e:  # noqa: BLE001 - a racer that raises is a finding, reported below
        out.put((None, f"{type(e).__name__}: {e}"))


def race(work: Path) -> None:
    ctx = mp.get_context("fork")
    for attempt in range(3):
        d = work / f"race{attempt}"
        barrier, out = ctx.Barrier(RACERS), ctx.Queue()
        procs = [ctx.Process(target=racer, args=(str(d), barrier, out)) for _ in range(RACERS)]
        for p in procs:
            p.start()
        res = [out.get(timeout=120) for _ in procs]
        for p in procs:
            p.join()
        raised = [r[1] for r in res if r[0] is None]
        if raised:
            fail(f"race {attempt}: a racer raised: {raised[0]}")
            return
        _, file_cert, _, made_again = keys.load_or_create(d)
        file_sum = hashlib.sha256(file_cert).hexdigest()
        made = sum(1 for m, _ in res if m)
        same = all(s == file_sum for _, s in res)
        left = [n for n in os.listdir(d) if n != keys.KEY_FILE]
        if made != 1 or not same or made_again or left:
            fail(f"race {attempt}: {made} of {RACERS} racers say they made the key (want 1), all hold "
                 f"the file's certificate: {same}, temporary files left: {left}")
            return
    ok(f"{RACERS} builders racing on the first run, 3 times: one makes the key, all use the file's")


def mismatched(work: Path) -> None:
    a = keys.load_or_create(work / "ka")[2].read_bytes()
    b = keys.load_or_create(work / "kb")[2].read_bytes()
    end = b"-----END PRIVATE KEY-----\n"
    mixed = a[:a.index(end) + len(end)] + b[b.index(b"-----BEGIN CERTIFICATE-----"):]
    d = work / "mixed"
    d.mkdir()
    (d / keys.KEY_FILE).write_bytes(mixed)
    try:
        keys.load_or_create(d)
        fail("a key file whose certificate belongs to another key was used")
    except keys.KeyFileError as e:
        if (d / keys.KEY_FILE).read_bytes() == mixed:
            ok(f"a certificate of another key is refused and the file kept: {str(e)[-40:]}")
        else:
            fail("the mismatched key file was changed")


def zip_with(path: Path, entries) -> None:
    with zipfile.ZipFile(path, "w") as z:
        for name, data, method in entries:
            z.writestr(name, data, method)


def gap(work: Path, key, cert) -> None:
    p = work / "gap.zip"
    zip_with(p, [("AndroidManifest.xml", MAN, zipfile.ZIP_DEFLATED)])
    d = bytearray(p.read_bytes())
    d[-22:-22] = b"bytes between the central directory and the end record"
    p.write_bytes(bytes(d))
    try:
        with open(p, "r+b") as f:
            sign.sign_in_place(f, key, cert)
        fail("an archive with bytes before its end record was signed")
    except sign.SignError as e:
        if p.read_bytes() == bytes(d):
            ok(f"bytes before the end record: refused, the file unchanged ({e})")
        else:
            fail("bytes before the end record: refused, but the file was changed")
    # An end record last in the file whose comment length is not 0 (the comment it names is
    # missing): only sign.py's comment check refuses it, a real comment already moves the record.
    p = work / "comment-length.zip"
    zip_with(p, [("AndroidManifest.xml", MAN, zipfile.ZIP_DEFLATED)])
    d = bytearray(p.read_bytes())
    struct.pack_into("<H", d, len(d) - 2, 5)
    p.write_bytes(bytes(d))
    try:
        with open(p, "r+b") as f:
            sign.sign_in_place(f, key, cert)
        fail("an end record with a comment length of 5 was signed")
    except sign.SignError:
        if p.read_bytes() == bytes(d):
            ok("an end record naming a comment: refused, the file unchanged")
        else:
            fail("an end record naming a comment: refused, but the file was changed")


def judged(work: Path, key, cert, apksigner: str, zipalign: str) -> None:
    def verify(label: str, p: Path) -> bool:
        with open(p, "r+b") as f:
            sign.sign_in_place(f, key, cert)
        r = subprocess.run([apksigner, "verify", "-v", "--min-sdk-version", "26", str(p)],
                           capture_output=True, text=True)
        if r.returncode == 0 and "Verified using v2 scheme (APK Signature Scheme v2): true" in r.stdout:
            return True
        err = next((ln for ln in (r.stdout + r.stderr).splitlines() if "ERROR" in ln), "?")
        fail(f"{label}: apksigner verify fails: {err}")
        return False

    head = 30 + len("AndroidManifest.xml") + len(MAN) + 30 + 1  # two local headers, names, manifest
    for mib in (1, 2):
        p = work / f"s1-{mib}m.apk"
        zip_with(p, [("AndroidManifest.xml", MAN, zipfile.ZIP_STORED),
                     ("a", b"\x55" * ((mib << 20) - head), zipfile.ZIP_STORED)])
        d = p.read_bytes()
        cd_off = struct.unpack_from("<I", d, len(d) - 6)[0]
        if cd_off != mib << 20:
            fail(f"fixture: section 1 is {cd_off:#x}, not {mib} MiB")
        elif verify(f"section 1 of exactly {mib} MiB", p):
            ok(f"section 1 of exactly {mib} MiB (no partial chunk): apksigner verify passes (v2)")
    p = work / "bigcd.apk"
    zip_with(p, [("AndroidManifest.xml", MAN, zipfile.ZIP_STORED)]
             + [(f"assets/{i:06d}_" + "n" * 100, b"", zipfile.ZIP_STORED) for i in range(16000)])
    d = p.read_bytes()
    cd_size = struct.unpack_from("<I", d, len(d) - 10)[0]
    if cd_size <= 2 << 20:
        fail(f"fixture: the central directory is {cd_size} bytes, not over 2 MiB")
    elif verify("a central directory over 2 MiB", p):
        ok(f"a central directory of {cd_size} bytes (3 chunks): apksigner verify passes (v2)")
    raw, p = work / "align-in.apk", work / "align.apk"
    zip_with(raw, [("AndroidManifest.xml", MAN, zipfile.ZIP_DEFLATED),
                   ("odd/x.bin", bytes(range(251)) * 49, zipfile.ZIP_STORED),
                   ("lib/arm64-v8a/libx.so", bytes(range(7)) * 1427, zipfile.ZIP_STORED)])
    subprocess.run([zipalign, "-f", "-p", "4", str(raw), str(p)], check=True, capture_output=True)
    before = p.read_bytes()
    cd_off = struct.unpack_from("<I", before, len(before) - 6)[0]
    if verify("a zipaligned archive", p):
        after = p.read_bytes()
        r = subprocess.run([zipalign, "-c", "-p", "4", str(p)], capture_output=True, text=True)
        if r.returncode == 0 and after[:cd_off] == before[:cd_off]:
            ok("a zipaligned archive signed: entries unchanged, zipalign -c -p 4 passes, apksigner v2")
        else:
            fail(f"a zipaligned archive signed: zipalign -c exit {r.returncode}, "
                 f"entries unchanged {after[:cd_off] == before[:cd_off]}")


def main() -> int:
    work = Path(sys.argv[1])
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    race(work)
    mismatched(work)
    key, cert, _, _ = keys.load_or_create(work / "ka")
    gap(work, key, cert)
    if len(sys.argv) > 3:
        judged(work, key, cert, sys.argv[2], sys.argv[3])
    else:
        ok("apksigner/zipalign checks skipped (no SDK)")
    print("SIGN FALSIFY: FAIL" if failed else "SIGN FALSIFY: PASS")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
