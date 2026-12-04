#!/usr/bin/env python3
"""The signer (builder/oot3d_builder/sign.py) and its key (keys.py) on a synthetic zip, judged by
the SDK's apksigner as a black box.

Usage: sign_check.py <workdir> [<apksigner>]
Without apksigner only the signer's own refusals and the key's reuse are checked.
Each mutation changes one rule of the spec (docs/reference/APK Signature Scheme v2 -
source.android.com.html, "Integrity-protected contents") inside this process and must make
apksigner fail; the unchanged signer (the control) must pass it. Section 1 is over 1 MiB, so the
chunk size and the chunk order matter.
Prints one "ok:" line per check and "SIGN CHECK: PASS", or "FAIL: ..." lines and exits 1.
"""
import hashlib
import os
import random
import shutil
import struct
import subprocess
import sys
import zipfile
from pathlib import Path

sys.path.insert(0, os.environ.get("BUILDER") or str(Path(__file__).resolve().parents[2] / "builder"))
from oot3d_builder import keys, sign  # noqa: E402

failed = False


def ok(msg):
    print(f"ok:   {msg}")


def fail(msg):
    global failed
    failed = True
    print(f"FAIL: {msg}")


def unsigned(path: Path) -> None:
    rnd = random.Random(2)
    with zipfile.ZipFile(path, "w") as z:
        z.writestr("AndroidManifest.xml", b"\x03\x00\x08\x00synthetic manifest" * 8, zipfile.ZIP_DEFLATED)
        z.writestr("classes.dex", b"dex\n035\0" * 100, zipfile.ZIP_DEFLATED)
        z.writestr("assets/big.bin", bytes(rnd.randrange(256) for _ in range(3 << 19)), zipfile.ZIP_STORED)
        z.writestr("assets/small.txt", b"small", zipfile.ZIP_STORED)


def mutated(mode: str):
    """Patches sign for one mode; returns the undo."""
    orig_digest, orig_chunk = sign.content_digest, sign.CHUNK

    def undo():
        sign.content_digest, sign.CHUNK = orig_digest, orig_chunk

    if mode == "none":
        pass
    elif mode == "chunk-512k":
        sign.CHUNK = 1 << 19
    elif mode == "chunk-2m":
        sign.CHUNK = 1 << 21
    elif mode == "order-4-3":
        sign.content_digest = lambda f, end, cd, eocd, progress=None: orig_digest(f, end, eocd, cd, progress)
    elif mode == "chunk-order":
        def rev(f, end, cd, eocd, progress=None):
            digests = []
            f.seek(0)
            sign._chunks(f.read, end, digests, None)
            for s in (cd, eocd):
                for i in range(0, len(s), sign.CHUNK):
                    c = s[i:i + sign.CHUNK]
                    digests.append(hashlib.sha256(b"\xa5" + struct.pack("<I", len(c)) + c).digest())
            digests.reverse()
            return hashlib.sha256(b"\x5a" + struct.pack("<I", len(digests)) + b"".join(digests)).digest()
        sign.content_digest = rev
    elif mode == "eocd-raw":
        # Section 4 with another central-directory offset than the signing block's.
        def moved(f, end, cd, eocd, progress=None):
            e = bytearray(eocd)
            struct.pack_into("<I", e, 16, end + 0x1000)
            return orig_digest(f, end, cd, bytes(e), progress)
        sign.content_digest = moved
    else:
        raise SystemExit(f"unknown mode {mode}")
    return undo


def main() -> int:
    work = Path(sys.argv[1])
    apksigner = sys.argv[2] if len(sys.argv) > 2 else None
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    base = work / "unsigned.zip"
    unsigned(base)
    key, cert, key_file, made = keys.load_or_create(work / "keys")
    key2, cert2, _, made2 = keys.load_or_create(work / "keys")
    if made and not made2 and cert == cert2:
        ok("the key is made once and reused: the same certificate on the second load")
    else:
        fail(f"key reuse: made {made}/{made2}, same certificate {cert == cert2}")

    for mode in ("none", "chunk-512k", "chunk-2m", "order-4-3", "chunk-order", "eocd-raw"):
        apk = work / f"{mode}.apk"
        shutil.copy(base, apk)
        undo = mutated(mode)
        try:
            with open(apk, "r+b") as f:
                sign.sign_in_place(f, key, cert)
        finally:
            undo()
        if zipfile.ZipFile(apk).testzip() is not None:
            fail(f"{mode}: the signed zip no longer reads")
        if not apksigner:
            continue
        r = subprocess.run([apksigner, "verify", "-v", "--min-sdk-version", "26", str(apk)],
                           capture_output=True, text=True)
        passed = r.returncode == 0 and "Verified using v2 scheme (APK Signature Scheme v2): true" in r.stdout
        if mode == "none":
            ok("the signer, unchanged: apksigner verify passes (v2)") if passed else \
                fail(f"the control fails apksigner: {r.stdout}{r.stderr}")
        elif passed:
            fail(f"mutation {mode}: apksigner verify passed")
        else:
            err = next((ln for ln in (r.stdout + r.stderr).splitlines() if "ERROR" in ln), "?")
            ok(f"mutation {mode}: apksigner verify fails ({err[:70]})")
    if not apksigner:
        ok("apksigner checks skipped (no SDK)")

    # Refusals: an archive already signed, one with a comment.
    try:
        with open(work / "none.apk", "r+b") as f:
            sign.sign_in_place(f, key, cert)
        fail("a signed archive was signed again")
    except sign.SignError as e:
        ok(f"a signed archive is refused: {e}")
    c = work / "comment.zip"
    shutil.copy(base, c)
    with zipfile.ZipFile(c, "a") as z:
        z.comment = b"x"
    try:
        with open(c, "r+b") as f:
            sign.sign_in_place(f, key, cert)
        fail("an archive with a comment was signed")
    except sign.SignError as e:
        ok(f"an archive with a comment is refused: {e}")
    if failed:
        print("SIGN CHECK: FAIL")
        return 1
    print("SIGN CHECK: PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
