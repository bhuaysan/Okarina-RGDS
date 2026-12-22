"""Turn private captures or a ROM catalogue into a Plus warmup list."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import shutil
import struct
import subprocess
import tempfile
from pathlib import Path


def compile_stages(out, sources, directory=None):
    """Compile the exact live conversion. Never populate a device snapshot here."""
    directory = directory or out/'spirv'
    directory.mkdir(exist_ok=True)
    source = Path(__file__).resolve().with_name('host-glsl.cpp')
    subprocess.run(['c++', '-std=c++20', source, '-o', directory/'host-glsl'], check=True)
    with (out/'sources.bin').open('rb') as stream:
        subprocess.run([directory/'host-glsl'], cwd=directory, stdin=stream, check=True)

    # Compile identical Vulkan text once. Keep all filenames for snapshot scoring.
    groups = {}
    for key in sources:
        name = key + '.frag'
        groups.setdefault((directory/name).read_bytes(), []).append(name)

    def compile_one(names):
        name = names[0]
        target = name + '.spv'
        subprocess.run(['glslangValidator', '--quiet', '-V', name, '-o', target],
                       cwd=directory, check=True)
        for alias in names[1:]:
            shutil.copyfile(directory/target, directory/(alias + '.spv'))
        return len(names) * (directory/target).stat().st_size

    with ThreadPoolExecutor(max_workers=8) as pool:
        return sum(pool.map(compile_one, [['main.vert'], *groups.values()]))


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


def catalogue(directory):
    vertex, *parts, end = (directory / "sources.bin").read_text("ascii").split("\0")
    stages = {part[:16]: part[16:] for part in parts}
    if any(len(k) != 16 or k.strip("0123456789abcdef") for k in stages):
        raise ValueError("Invalid catalogue key")
    if end or len(stages) != len(parts) or not all(
            t.startswith("#version 310 es\n") for t in (vertex, *stages.values())):
        raise ValueError("Invalid catalogue sources")
    jobs = json.loads((directory / "catalog.json").read_text())
    if not 1 <= len(jobs) <= 4096:
        raise ValueError("Expected 1..4096 catalogue jobs")
    for state, packed, key in jobs:
        if (len(state) != 12 or any(type(i) is not int or not 0 <= i <= 65535 for i in state)
                or type(packed) is not int or packed not in (0, 1)):
            raise ValueError("Invalid catalogue state")
        yield tuple(state), packed, (vertex, stages[key])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--catalog", type=Path)
    parser.add_argument("--precompile", action="store_true")
    parser.add_argument("paths", nargs="*")
    args = parser.parse_args()
    if args.catalog:
        if args.paths:
            parser.error("--catalog takes its own boot.bin")
        resident = list(recipes(args.catalog / "boot.bin"))
        jobs = list(catalogue(args.catalog))
        if not 1 <= len(resident) <= 768 or jobs[:len(resident)] != resident:
            raise ValueError("Expected boot.bin to be a 1..768 job catalogue prefix")
        print(f"#define PLAY_RESIDENT_COUNT {len(resident)}")
        inputs = [jobs]
    else:
        inputs = map(recipes, args.paths)
    binaries = {}
    if args.precompile:
        if not args.catalog:
            parser.error("--precompile needs --catalog")
        # Always regenerate from this catalogue and the current live converter.
        _, *parts, _ = (args.catalog / "sources.bin").read_text("ascii").split("\0")
        with tempfile.TemporaryDirectory(dir=Path("build").resolve()) as tmp:
            compile_stages(args.catalog, [part[:16] for part in parts], Path(tmp))
            for part in parts:
                binaries[part[16:]] = (Path(tmp)/(part[:16]+".frag.spv")).read_bytes()
    modules = {}
    first = []
    reuse = []
    stages = {}
    seen = set()
    jobs = []
    for group in inputs:
        for recipe in group:
            if recipe in seen:
                if args.catalog:
                    raise ValueError("Duplicate catalogue variant")
                continue
            seen.add(recipe)
            state, packed, sources = recipe
            for source in sources:
                if source not in stages:
                    name = f"stage{len(stages)}"
                    stages[source] = name
                    print(f"static const char {name}[] = {json.dumps(source)};")
            names = ", ".join(stages[s] for s in sources)
            fields = ", ".join(map(str, state))
            code = "NULL, 0"
            if binaries:
                data = binaries[sources[1]]
                (reuse if data in modules else first).append(len(jobs))
                if data not in modules:
                    name = f"module{len(modules)}"
                    modules[data] = name
                    words = struct.unpack(f"<{len(data)//4}I", data)
                    if len(words) < 5 or words[0] != 0x07230203:
                        raise ValueError("Invalid SPIR-V")
                    print(f"static const uint32_t {name}[] = {{" + ",".join(map(str, words)) + "};")
                code = f"{modules[data]}, {len(data)//4}"
            jobs.append(f"  {{{{0, {fields}}}, {packed}, {names}, {code}}},")
    if not seen or (not args.catalog and len(seen) > 768):
        raise ValueError("Expected 1..768 pipelines, leaving space for live draws")
    if binaries:
        # Keep slot assignments and promotions in catalogue order. Give workers
        # different modules first so they rarely race on a cold driver cache.
        print("#define PLAY_BOOT_ORDER")
        print("static const uint16_t boot_order[] = {" + ",".join(map(str, first + reuse)) + "};")
    print("static const BootRecipe recipes[] = {")
    print("\n".join(jobs))
    print("};")


if __name__ == "__main__":
    main()
