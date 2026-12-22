"""Turn local Plus captures into a build-private pipeline warmup list."""
import json
import struct
import sys
from pathlib import Path


def recipes(path):
    with Path(path).open("rb") as stream:
        while header := stream.read(56):
            _, *state, packed = struct.unpack("<14i", header)
            if packed not in (0, 1):
                raise ValueError("Invalid vertex layout")
            sources = []
            for _ in range(2):
                size, = struct.unpack("<I", stream.read(4))
                source = stream.read(size)
                if (len(source) != size or not source.startswith(b"#version 310 es\n")
                        or b"\0" in source):
                    raise ValueError("Invalid shader capture")
                sources.append(source.decode("ascii"))
            yield tuple(state), packed, tuple(sources)


def main():
    stages = {}
    seen = set()
    jobs = []
    for path in sys.argv[1:]:
        for recipe in recipes(path):
            if recipe in seen:
                continue
            seen.add(recipe)
            state, packed, sources = recipe
            for source in sources:
                if source not in stages:
                    name = f"stage{len(stages)}"
                    stages[source] = name
                    print(f"static const char {name}[] = {json.dumps(source)};")
            args = ", ".join(stages[s] for s in sources)
            fields = ", ".join(map(str, state))
            jobs.append(f"  {{{{0, {fields}}}, {packed}, {args}}},")
    if not seen or len(seen) > 768:
        raise ValueError("Expected 1..768 pipelines, leaving space for live draws")
    print("static const BootRecipe recipes[] = {")
    print("\n".join(jobs))
    print("};")


if __name__ == "__main__":
    main()
