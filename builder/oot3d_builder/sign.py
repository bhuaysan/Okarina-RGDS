"""APK Signature Scheme v2, one signer, RSASSA-PKCS1-v1_5 with SHA2-256.

Source: docs/reference/APK Signature Scheme v2 - source.android.com.html (the public specification,
https://source.android.com/docs/security/features/apksigning/v2), quoted as [spec, <section>]:

- [spec, APK signing block / Format]: "size of block in bytes (excluding this field) (uint64)",
  "Sequence of uint64-length-prefixed ID-value pairs: ID (uint32), value", "size of block in
  bytes - same as the very first field (uint64)", "magic 'APK Sig Block 42' (16 bytes)"; the block
  sits "immediately before the ZIP Central Directory"; the v2 block's ID is 0x7109871a.
- [spec, APK signature scheme v2 block / Format]: "all numeric values are little-endian, all
  length-prefixed fields use uint32 for length": signers > signer > (signed data, signatures,
  public key); signed data > (digests, certificates, additional attributes).
- [spec, Signature algorithm IDs]: 0x0103 "RSASSA-PKCS1-v1_5 with SHA2-256 digest".
- [spec, Integrity-protected contents]: sections 1 (entries, up to the signing block), 3 (central
  directory) and 4 (end of central directory) "split into consecutive 1 MB (2^20 bytes) chunks";
  a chunk's digest is over "byte 0xa5, the chunk's length in bytes (little-endian uint32), and the
  chunk's contents"; the top-level digest over "byte 0x5a, the number of chunks (little-endian
  uint32), and the concatenation of digests of the chunks in the order the chunks appear in the
  APK"; in section 4 "the field containing the offset of ZIP Central Directory must be treated as
  containing the offset of the APK signing block".
- [spec, Verification] step 3: the signature is verified "against signed data using public key";
  the "SubjectPublicKeyInfo of the first certificate" must equal the public key.

The signature covers the signed data's bytes without their own length prefix.
"""
from __future__ import annotations

import hashlib
import struct
from typing import BinaryIO, Callable

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import padding, rsa

CHUNK = 1 << 20
MAGIC = b"APK Sig Block 42"
V2_BLOCK_ID = 0x7109871A
RSA_PKCS1_SHA256 = 0x0103
EOCD_SIG = 0x06054B50
EOCD_SIZE = 22
EOCD_CD_OFFSET = 16  # the end record's "offset of start of central directory" (APPNOTE 4.3.16)

Progress = Callable[[int], None]


class SignError(Exception):
    """The archive cannot be signed as it is."""


def lp(b: bytes) -> bytes:
    """uint32-length-prefixed."""
    return struct.pack("<I", len(b)) + b


def _chunks(read: Callable[[int], bytes], size: int, digests: list[bytes],
            progress: Progress | None) -> None:
    left = size
    while left:
        n = min(CHUNK, left)
        b = read(n)
        if len(b) != n:
            raise SignError("the archive changed while it was being signed")
        digests.append(hashlib.sha256(b"\xa5" + struct.pack("<I", n) + b).digest())
        left -= n
        if progress:
            progress(n)


def content_digest(f: BinaryIO, entries_end: int, central: bytes, eocd: bytes,
                   progress: Progress | None = None) -> bytes:
    """The top-level SHA-256 over sections 1, 3 and 4, in that order [spec, Integrity-protected
    contents]. `eocd` must already hold the signing block's offset in its central-directory field."""
    digests: list[bytes] = []
    f.seek(0)
    _chunks(f.read, entries_end, digests, progress)
    for section in (central, eocd):
        pos = 0

        def read(n: int, s: bytes = section) -> bytes:
            nonlocal pos
            pos += n
            return s[pos - n:pos]

        _chunks(read, len(section), digests, None)
    return hashlib.sha256(b"\x5a" + struct.pack("<I", len(digests)) + b"".join(digests)).digest()


def signing_block(digest: bytes, key: rsa.RSAPrivateKey, cert_der: bytes) -> bytes:
    """The APK signing block holding one v2 signer."""
    digests = lp(lp(struct.pack("<I", RSA_PKCS1_SHA256) + lp(digest)))
    certificates = lp(lp(cert_der))
    attributes = lp(b"")
    signed_data = digests + certificates + attributes
    signature = key.sign(signed_data, padding.PKCS1v15(), hashes.SHA256())
    signatures = lp(lp(struct.pack("<I", RSA_PKCS1_SHA256) + lp(signature)))
    public_key = key.public_key().public_bytes(serialization.Encoding.DER,
                                               serialization.PublicFormat.SubjectPublicKeyInfo)
    signer = lp(signed_data) + signatures + lp(public_key)
    v2 = lp(lp(signer))
    pair = struct.pack("<QI", 4 + len(v2), V2_BLOCK_ID) + v2
    size = len(pair) + 8 + len(MAGIC)  # everything after the first size field
    return struct.pack("<Q", size) + pair + struct.pack("<Q", size) + MAGIC


def sign_in_place(f: BinaryIO, key: rsa.RSAPrivateKey, cert_der: bytes,
                  progress: Progress | None = None) -> None:
    """Signs the unsigned zip in f (opened r+b): the signing block goes in before the central
    directory, the end record's offset moves past it."""
    f.seek(0, 2)
    size = f.tell()
    if size < EOCD_SIZE:
        raise SignError("not a zip: too short")
    f.seek(size - EOCD_SIZE)
    eocd = f.read(EOCD_SIZE)
    sig, _, _, _, _, cd_size, cd_off, comment = struct.unpack("<IHHHHIIH", eocd)
    # Only an archive this builder wrote is signed: no comment, the end record last, the central
    # directory right before it [spec, Verification step 1].
    if sig != EOCD_SIG or comment != 0:
        raise SignError("the archive does not end with a plain end-of-central-directory record")
    if cd_off + cd_size != size - EOCD_SIZE:
        raise SignError("the central directory is not followed immediately by the end record")
    if cd_off >= len(MAGIC):
        f.seek(cd_off - len(MAGIC))
        if f.read(len(MAGIC)) == MAGIC:
            raise SignError("the archive is already signed")
    f.seek(cd_off)
    central = f.read(cd_size)
    # Section 4 as digested: the central directory's offset field holds the signing block's
    # offset, which is where the central directory starts now.
    digest = content_digest(f, cd_off, central, eocd, progress)
    block = signing_block(digest, key, cert_der)
    new_eocd = bytearray(eocd)
    struct.pack_into("<I", new_eocd, EOCD_CD_OFFSET, cd_off + len(block))
    if cd_off + len(block) >= 0xFFFFFFFF:
        raise SignError("the signed APK would need Zip64")
    f.seek(cd_off)
    f.write(block + central + bytes(new_eocd))
    f.truncate()
