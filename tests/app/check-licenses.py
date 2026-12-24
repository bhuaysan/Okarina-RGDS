"""Check the exact notices in APKs or an installed BananaOS folder."""
from pathlib import Path
import os
import sys
import zipfile

sdk = Path(os.environ.get("ANDROID_SDK", Path.home() / "Tools/android-sdk"))
ndk = Path(os.environ.get("ANDROID_NDK", sdk / "ndk/27.2.12479018"))
llvm = ndk / "toolchains/llvm/prebuilt/linux-x86_64"
common = (Path("licenses/Android.txt"), llvm / "sysroot/NOTICE", llvm / "NOTICE")
gcc = (Path("licenses/Plus.txt"), Path("licenses/GCC-exception.txt"))
for package in map(Path, sys.argv[1:]):
    plus = package.is_dir()
    if plus:
        license_text = (package / "LICENSE").read_bytes()
        notices = (package / "THIRD-PARTY.txt").read_bytes()
    else:
        with zipfile.ZipFile(package) as apk:
            license_text = apk.read("assets/licenses/LICENSE")
            notices = apk.read("assets/licenses/THIRD-PARTY.txt")
    if license_text != Path("LICENSE").read_bytes():
        sys.exit(f"{package}: GPL differs")
    if not plus and (ndk / "NOTICE.toolchain").read_bytes() not in notices:
        sys.exit(f"{package}: missing NDK shader compiler notices")
    for source in common + gcc:
        data = source.read_bytes()
        if not data or (data in notices) != (plus or source in common):
            sys.exit(f"{package}: wrong notice set for {source}")
