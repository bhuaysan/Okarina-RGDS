"""The player's signing key: made once, kept in the user's config directory, reused for every build.

Android installs a new APK over an installed one only when both are signed by the same certificate;
otherwise only after an uninstall (docs/builder.md, "Sign"); the saves outlive that since ROADMAP
item 140 (Okarina-RGDS/saves in shared storage), the app's other files do not. So the key is
never replaced: once the file exists it is only read, and a damaged file stops the build instead
of being made again.

The key and its self-signed certificate share one PEM file, written whole to a temporary name and
then linked to its final name, which fails when another builder made the file first; that one is
then used. Where the file system has no hard links (FAT, exFAT, some shares) the final name is
created exclusively instead (O_EXCL), with the same outcome.
"""
from __future__ import annotations

import datetime
import hashlib
import os
import sys
import tempfile
from pathlib import Path

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import rsa
from cryptography.x509.oid import NameOID

KEY_FILE = "signing-key.pem"
KEY_BITS = 2048
VALID_YEARS = 50


class KeyFileError(Exception):
    """The key file exists but cannot be used."""


def config_dir() -> Path:
    """Where the key lives: OOT3D_BUILDER_HOME, else the platform's per-user config directory."""
    env = os.environ.get("OOT3D_BUILDER_HOME")
    if env:
        return Path(env)
    if sys.platform == "win32":
        base = Path(os.environ.get("APPDATA") or Path.home() / "AppData" / "Roaming")
    elif sys.platform == "darwin":
        base = Path.home() / "Library" / "Application Support"
    else:
        base = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
    return base / "oot3d-builder"


def _make() -> bytes:
    key = rsa.generate_private_key(public_exponent=65537, key_size=KEY_BITS)
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, "Okarina RGDS player key")])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (x509.CertificateBuilder()
            .subject_name(name).issuer_name(name)
            .public_key(key.public_key())
            .serial_number(x509.random_serial_number())
            .not_valid_before(now - datetime.timedelta(days=1))
            .not_valid_after(now + datetime.timedelta(days=365 * VALID_YEARS))
            .sign(key, hashes.SHA256()))
    return (key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                              serialization.NoEncryption())
            + cert.public_bytes(serialization.Encoding.PEM))


def _load(path: Path) -> tuple[rsa.RSAPrivateKey, bytes]:
    data = path.read_bytes()
    try:
        key = serialization.load_pem_private_key(data, password=None)
        cert = x509.load_pem_x509_certificate(data)
    except (ValueError, TypeError) as e:
        raise KeyFileError(f"the signing key {path} cannot be read ({e}); it is not made again, "
                        "because a new key cannot update the installed game - restore it from "
                        "your backup") from None
    if not isinstance(key, rsa.RSAPrivateKey):
        raise KeyFileError(f"the signing key {path} is not an RSA key")
    spki = serialization.PublicFormat.SubjectPublicKeyInfo
    der = serialization.Encoding.DER
    if cert.public_key().public_bytes(der, spki) != key.public_key().public_bytes(der, spki):
        raise KeyFileError(f"in {path} the certificate does not belong to the key")
    return key, cert.public_bytes(der)


def load(directory: Path | None = None) -> tuple[rsa.RSAPrivateKey, bytes, Path]:
    """(key, certificate DER, the file) of an existing key; a missing one is refused, never made
    (the release shell's signer must stay the same, ROADMAP item 144)."""
    path = (directory or config_dir()) / KEY_FILE
    if not os.path.lexists(path):
        raise KeyFileError(f"no signing key at {path}: the shell is signed with an existing key "
                           "(a build makes one), never with a new one")
    key, cert = _load(path)
    return key, cert, path


def load_or_create(directory: Path | None = None) -> tuple[rsa.RSAPrivateKey, bytes, Path, bool]:
    """(key, certificate DER, the file, whether it was made now)."""
    d = directory or config_dir()
    path = d / KEY_FILE
    if os.path.lexists(path):
        key, cert = _load(path)
        return key, cert, path, False
    d.mkdir(parents=True, exist_ok=True, mode=0o700)
    fd, tmp = tempfile.mkstemp(prefix=".signing-key-", dir=d)  # mode 0600
    made = False
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(_make())
            f.flush()
            os.fsync(f.fileno())
        try:
            os.link(tmp, path)
            made = True
        except FileExistsError:
            pass  # another builder was first: its key is the key
        except OSError:
            # No hard links here (FAT, exFAT, some network shares): create the file exclusively.
            try:
                out = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
            except FileExistsError:
                out = -1
            if out != -1:
                with os.fdopen(out, "wb") as f:
                    f.write(Path(tmp).read_bytes())
                    f.flush()
                    os.fsync(f.fileno())
                made = True
    finally:
        os.unlink(tmp)
    key, cert = _load(path)
    return key, cert, path, made


# The window reminds the player to back up the key until they export it or say they did; the
# answer is kept beside the key, so it outlives the window and a new key starts without it.
EXPORTED_FILE = "key-backed-up"


def backed_up(directory: Path | None = None) -> bool:
    """Whether the player exported the key or said they backed it up, for the key there now."""
    d = directory or config_dir()
    try:
        return (d / EXPORTED_FILE).read_text().strip() == _fingerprint(d / KEY_FILE)
    except (OSError, ValueError):  # a damaged marker is no backup
        return False


def _fingerprint(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def mark_backed_up(directory: Path | None = None) -> None:
    """Remember that this key (by its file's hash) is backed up."""
    d = directory or config_dir()
    (d / EXPORTED_FILE).write_text(_fingerprint(d / KEY_FILE) + "\n")


def export(dest: Path, directory: Path | None = None) -> None:
    """A copy of the key file at dest (readable by its owner only), then marked as backed up.
    Never the key file itself, and never over an existing file: a backup replaces nothing."""
    d = directory or config_dir()
    src, dest = d / KEY_FILE, Path(dest)
    data = src.read_bytes()
    _load(src)  # a damaged key is not exported as a backup
    if dest.exists() and os.path.samefile(src, dest):
        raise KeyFileError("the backup would be the key file itself: choose another place")
    fd = os.open(dest, os.O_CREAT | os.O_EXCL | os.O_WRONLY, 0o600)
    try:
        with os.fdopen(fd, "wb") as f:
            f.write(data)
            f.flush()
            os.fsync(f.fileno())
    except BaseException:
        dest.unlink(missing_ok=True)  # a half-written copy must not look like a backup
        raise
    mark_backed_up(d)
