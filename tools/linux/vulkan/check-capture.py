"""Compare the ARM guest's complete graphics and audio output, outside timing runs."""
import os
from pathlib import Path
import struct
import subprocess
import sys
import tempfile


def capture(root, state, first, blocks, option, quad, ahead):
    (root / "cap").mkdir()
    (root / "save").mkdir()
    env = dict(os.environ, VECTOR_BLOCKS="1")
    for key in ("SHORT_AHEAD", "QUAD_BLOCKS", "HISTORY_AHEAD", "LIST_AHEAD", "GUEST_LEVER",
                "BOSS_PATTERN", "FLOW_TRACE", "SPAN_TRACE"):
        env.pop(key, None)
    if option:
        env[option] = "1"
    with (root / "log").open("w") as log:
        result = subprocess.run([
            "sh", "tools/run-guest.sh", "build/import/code.elf", "900", "build/vk/game/step-guest",
            "--romfs", "build/import/romfs.bin:0:469812208", "--save-dir", root / "save",
            "--frames", "16935", "--lever", "1032", "--state-load", state,
            "--input-script", "build/plus-runs/20261221-024458-dev61-played/recording/play.input",
            "--capture", root / "cap", "--audio-out", root / "out.wav",
        ], env=env, stdout=log, stderr=subprocess.STDOUT)
    log = (root / "log").read_text()
    if (result.returncode != 4 or "guest: END after 16935 frames" not in log or
            f"guest: quad {quad} ahead {ahead}\n" not in log or "guest: vector 1\n" not in log):
        raise SystemExit(f"Guest failed for {option}\n{log[-1000:]}")
    index = (root / "cap/index.bin").read_bytes()
    ids = [row[0] for row in struct.iter_unpack("<4I", index[16:])]
    if ids != list(range(first, 16936)) or (root / "out.wav").stat().st_size != 44 + 640*blocks:
        raise SystemExit(f"Incomplete output for {option}")


def check(late):
    source = ("build/vk/drain/late", 15301, 5571) if late else ("build/vk/encounter/state", 7501, 32162)
    trials = [("QUAD_BLOCKS", 1, 8), ("LIST_AHEAD", 0, 96)]
    if late:
        trials.extend([("SHORT_AHEAD", 0, 3), ("HISTORY_AHEAD", 0, 32)])
    with tempfile.TemporaryDirectory(dir="build/vk") as reference:
        capture(Path(reference), *source, None, 0, 8)
        print(f"Reference from {source[1]} through 16935, {source[2]} audio blocks", flush=True)
        for option, quad, ahead in trials:
            with tempfile.TemporaryDirectory(dir="build/vk") as work:
                capture(Path(work), *source, option, quad, ahead)
                for name in ("cap/index.bin", "cap/capture.bin", "out.wav"):
                    subprocess.run(["cmp", Path(reference)/name, Path(work)/name], check=True)
                print(f"{option} identical", flush=True)


if __name__ == "__main__":
    if sys.argv[1:] not in ([], ["--late"]):
        sys.exit("Usage: check-capture.py [--late]")
    check(bool(sys.argv[1:]))
