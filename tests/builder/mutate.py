#!/usr/bin/env python3
"""The builder's CLI with its signing made to fail after the zip is written: the output must stay
as it was (build.py renames the APK into place only when it is signed).

Usage: mutate.py sign-fails <oot3d-builder arguments...>
"""
import os
import sys
from pathlib import Path

sys.path.insert(0, os.environ.get("BUILDER") or str(Path(__file__).resolve().parents[2] / "builder"))
from oot3d_builder import cli, sign  # noqa: E402

if sys.argv[1] != "sign-fails":
    sys.exit(f"unknown mode {sys.argv[1]}")


def boom(*a, **k):
    raise sign.SignError("injected by tests/builder/mutate.py")


sign.sign_in_place = boom
sys.exit(cli.main(sys.argv[2:]))
