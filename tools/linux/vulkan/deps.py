"""Stage the Plus Vulkan compiler and private driver from pinned arm64 Debian packages."""
import hashlib
from pathlib import Path
import subprocess
import sys

root = Path(sys.argv[1])
cache = root / 'deb'
cache.mkdir(parents=True, exist_ok=True)
notices = []
for line in Path(__file__).with_name('arm64.sha256').read_text().splitlines():
    digest, path = line.split()
    package = cache / Path(path).name
    if not package.exists() or hashlib.sha256(package.read_bytes()).hexdigest() != digest:
        temp = package.with_suffix('.part')
        subprocess.run(['curl', '-fsSL', '--retry', '2', '-o', temp,
                        'https://deb.debian.org/debian/' + path], check=True)
        if hashlib.sha256(temp.read_bytes()).hexdigest() != digest:
            sys.exit(f'build-linux: wrong SHA256 for {package}')
        temp.replace(package)
    with subprocess.Popen(['ar', 'p', package, 'data.tar.xz'], stdout=subprocess.PIPE) as archive:
        subprocess.run(['tar', '-xJ', '-C', root, './usr'], stdin=archive.stdout, check=True)
        if archive.wait():
            sys.exit(f'build-linux: cannot unpack {package}')
    name = package.name.split('_')[0]
    if name != 'libc6':  # link input only, never copied to the handheld
        notices.append(package.name.encode() + b'\n' +
                       (root / 'usr/share/doc' / name / 'copyright').read_bytes())
(root / 'NOTICES.txt').write_bytes(b'\n\n'.join(notices))
