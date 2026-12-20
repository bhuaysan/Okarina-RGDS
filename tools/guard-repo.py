"""Check tracked files or every path and blob in HEAD's ancestry."""
import argparse
import os
import re
import subprocess
import sys

DROP = (b"ROMFILE", b"romfile", b"Savefiles", b"savefiles", b".roms", b"dumps")
GENERATED = (b"build/", b"gen/", b"runtime/gen/", b"extracted/", b"assets/", b"romfs/")
ARTIFACT = re.compile(rb"\.(cci|cia|cxi|3ds|app|ncch|romfs|zar|shbin|bcsar|bcstm|bffnt|zsi|elf|apk)\Z", re.I)
SECRET = re.compile(rb"\.jks|\.(p12|pfx)\Z|(^|/)(store-password|key-password)\Z|"
                    rb"\.keystore|\.pem|keystore\.properties|^\.env", re.I)


def git(*args, data=None):
    return subprocess.check_output(["git", "--no-replace-objects", *args], input=data)


def violation(path, size):
    if ARTIFACT.search(path):
        return "game data or executable"
    if path.startswith(GENERATED) or path.partition(b"/")[0] in DROP:
        return "generated or private path"
    if SECRET.search(path):
        return "signing material or secret"
    if size > 1048576 and not path.startswith(b"docs/"):
        return "over 1 MiB outside docs/"


def working_tree():
    for directory in DROP:
        if os.path.isdir(directory) and subprocess.call(["git", "check-ignore", "-q", directory]):
            yield f"{directory!r} exists but is not ignored"
    for path in git("ls-files", "-z").split(b"\0"):
        if path:
            try:
                size = os.lstat(path).st_size
            except FileNotFoundError:
                size = 0  # Locally deleted files still have a tracked name.
            reason = violation(path, size)
            if reason:
                yield f"{reason}: {path!r}"


def history():
    if git("rev-parse", "--is-shallow-repository").strip() != b"false":
        raise ValueError("shallow checkout, fetch full history with git fetch --unshallow")

    # A root plus every new side of a diff covers every historical path. Walk
    # all parents and include changes introduced by the merge itself. A bare
    # rev-list --objects can give just one name for a blob used at many paths.
    raw = git("log", "--format=", "--raw", "--root", "--diff-merges=first-parent",
              "--no-renames", "--no-abbrev", "--no-color", "-z", "HEAD", "--")
    fields = iter(raw.split(b"\0"))
    paths = {}
    for header in fields:
        if not header:
            continue
        _, mode, _, oid, status = header.split()
        path = next(fields)
        if status != b"D" and mode != b"160000":  # Submodule commits are external.
            paths.setdefault(oid, set()).add(path)

    sizes = git("cat-file", "--batch-check=%(objectname) %(objecttype) %(objectsize)",
                data=b"".join(oid + b"\n" for oid in paths))
    for line in sizes.splitlines():
        oid, kind, size = line.split()
        if kind != b"blob":
            raise ValueError(f"expected blob {oid.decode()}")
        for path in sorted(paths.pop(oid)):
            reason = violation(path, int(size))
            if reason:
                yield f"{reason}: {path!r} {oid.decode()}"
    if paths:
        raise ValueError("incomplete blob metadata")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--history", action="store_true", help="check HEAD and all its ancestors")
    args = parser.parse_args()
    label = "HISTORY GUARD" if args.history else "GUARD"
    failed = False
    try:
        for error in history() if args.history else working_tree():
            print(f"{label}: {error}", file=sys.stderr)
            failed = True
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"{label}: ERROR {error}", file=sys.stderr)
        return 2
    if failed:
        print(f"{label}: FAILED", file=sys.stderr)
        return 1
    print(f"{label}: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
