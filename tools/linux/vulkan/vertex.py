"""Generate guarded vertex shader variants from the fixed replay catalogue."""
from collections import defaultdict
from pathlib import Path
import re
import struct
import subprocess
import sys

fight = sys.argv[1:] == ["fight"]
root = Path("build/vk/fight/sequence" if fight else "build/vk/sequence")
out = root / "vsbench"
out.mkdir(exist_ok=True)


def guards():
    # Build one partial key per shader pair. No draw numbers or per-frame
    # decisions are saved. The live draw checks every bit we specialize.
    if fight:
        # The host decoder intersected constants and branch outcomes on
        # both displays, without storing vertex buffers for every frame.
        for n, line in enumerate((root / "observed.txt").read_text().splitlines(), 1):
            program, mask, bits, *words = map(int, line.split())
            if program != n or bits & ~mask or len(words) % 5:
                raise ValueError(f"invalid guard for program {n}")
            values = {words[i]: struct.pack("<4I", *words[i+1:i+5])
                      for i in range(0, len(words), 5)}
            yield program, mask, bits, values
        return
    keys = defaultdict(set)
    constants = defaultdict(dict)
    with (root / "assets.dat").open("rb") as f:
        first, frames, states, _, _, maximum = struct.unpack("<6i", f.read(24))
        if (first, frames) != (9900, 180) or not 0 < states <= 640 or not 0 < maximum <= 32 << 20:
            raise ValueError("unexpected boss catalogue")
        programs = [struct.unpack("<16i", f.read(64))[0] for _ in range(states)]
        if any(not 0 < p < 256 for p in programs):
            raise ValueError("invalid shader ID")
    with (root / "frames.dat").open("rb") as f:
        for k in range(first, first + frames):
            frame, n, size = struct.unpack("<3i", f.read(12))
            if frame != k or not 0 < n <= 640 or not n * 3072 <= size <= maximum:
                raise ValueError("unexpected frame")
            slots = [struct.unpack("<5i", f.read(20))[0] for _ in range(n)]
            data = f.read(size)
            if len(data) != size or any(not 0 <= slot < states for slot in slots):
                raise ValueError(f"invalid material data in frame {k}")
            for i, slot in enumerate(slots):
                base = i * 3072
                w, = struct.unpack_from("<f", data, base + 89*16 + 12)
                x, y = struct.unpack_from("<2f", data, base + 93*16)
                bits, = struct.unpack_from("<I", data, base + 172*16)
                if extra:
                    values = constants[programs[slot]]
                    for reg in range(89, 96):
                        pos = base + reg*16
                        value = data[pos:pos+16]
                        if values.setdefault(reg, value) != value:
                            values[reg] = None
                keys[programs[slot]].add((bits & 2046) | int(x == w or y == w))
        if f.read(1) or set(programs) != set(keys):
            raise ValueError("frame stream and catalogue disagree")
    for program, values in sorted(keys.items()):
        value = min(values)
        mask = 2047
        for other in values:
            mask &= ~(value ^ other)
        yield program, mask, value & mask, constants[program]


def once(text, before, after):
    if text.count(before) != 1:
        raise ValueError(f"unexpected generated shader at {before}")
    return text.replace(before, after)


def branch(src, mask, bits):
    # The first branch compares c93.x/y against c89.w. Bit zero holds
    # this predicate. The other bits describe PICA boolean uniforms.
    if mask & 1:
        prefix = "draws[gl_InstanceID]." if "draws[gl_InstanceID]" in src else ""
        predicate = (f"  r[0].xy = ({prefix}c[89].wwww).xy;\n"
                     "  {\n"
                     f"    vec4 s = {prefix}c[93].xyyy;\n"
                     "    vec4 u = r[0].xyyy;\n"
                     "    cmp = bvec2(s.x == u.x, s.y == u.y);\n"
                     "  }\n  ")
        src = once(src, predicate + "if ((cmp.x == true) || (cmp.y == true))",
                   predicate + ("if (true)" if bits & 1 else "if (false)"))

    def replace(m):
        bit = int(m[1])
        if bit <= 1 or bit & (bit - 1):
            if bit == 1:
                return m[0]  # The guard uses bit zero for the comparison.
            raise ValueError("unexpected boolean mask")
        if not (bit & mask):
            return m[0]
        return "true" if bits & bit else "false"
    return re.sub(r"\((?:draws\[gl_InstanceID\]\.)?pica_b & (\d+)\) != 0", replace, src)


def vary(src, frag):
    # Remove unused outputs in both interfaces. Position also feeds
    # gl_Position, so keep its value local if the fragment never reads it.
    for i in range(7):
        name = f"pica_o{i}"
        if len(re.findall(rf"\b{name}\b", frag)) != 1:
            continue
        decl = f"layout(location={i})"
        frag = once(frag, f"{decl} in vec4 {name};", "")
        src = once(src, f"{decl} out vec4 {name};", f"vec4 {name};" if i == 0 else "")
        if i:
            src = once(src, f"  {name} = o[{i}];", "")
    return src, frag


def address(src):
    # Every call computes both address lanes from the same scalar product.
    # Load the three rows once for position and normal. Keep MOVA, the
    # signed-byte range check, wrap and the out-of-range constant value.
    calls = re.findall(r"r\[1\]\.xy = [^;]*\.wwww\) \* \(v6\.(xxxx|yyyy|zzzz|wwww)\)\)\.xy;\n  r\[1\]\.w = [^;]+;\n  f266_9\(\);", src)
    if len(calls) != 5 or src.count("  f266_9();") != len(calls):
        raise ValueError("unexpected address inputs")
    prefix = "draws[gl_InstanceID]." if "draws[gl_InstanceID]" in src else ""
    src = once(src, f"return k > 95 ? vec4(1.0) : {prefix}c[k];",
               f"return mix({prefix}c[min(k, 95)], vec4(1.0), bvec4(k > 95));")
    for row in (20, 21, 22):
        for lane in "xy":
            src = once(src, f"crel({row}, a0.{lane})", f"row{row}")
    return once(src, "    a0.y = mova(s.y);\n  }", "  }\n" + "\n".join(
        f"  vec4 row{row} = crel({row}, a0.x);" for row in (20, 21, 22)))


def math(src):
    # Select zero only for the PICA zero/infinity exception. The two
    # directional tests replace the floating-point boolean arithmetic.
    for fn, a, b in (("pmulf", "f", "x"), ("pmul", "a", "b")):
        result = f"  vec4 p = {a} * {b};\n"
        for x, y in ([(a, b)] if fn == "pmulf" else [(a, b), (b, a)]):
            result += f"  p = mix(p, mix(p, vec4(0.0), equal({x}, vec4(0.0))), isinf({y}));\n"
        before = re.search(rf"vec4 {fn}\([^{{]+\{{\n([^}}]+)\}}", src)
        src = once(src, before[1], result + "  return p;\n")
    return src


compiled = {}


def compile_stage(src, stage, target):
    if stage == "vert":
        src = src.replace("gl_InstanceID", "gl_InstanceIndex")
        src = once(src, "void main()", "void guest_main()")
        src += "\nvoid main(){ guest_main(); gl_Position.z = 0.5*(gl_Position.z+gl_Position.w); }\n"
    src = once(src, "#version 310 es", "#version 450")
    if src not in compiled:
        subprocess.run(["glslangValidator", "--quiet", "--stdin", "-S", stage,
                        "-V", "-o", str(target)], input=src, text=True, check=True)
        compiled[src] = target.read_bytes()
    else:
        target.write_bytes(compiled[src])


def narrow(src, frag):
    for i in range(2, 5):
        name = f"pica_o{i}"
        if name not in frag:
            continue
        reads = re.findall(rf"\b{name}\b(\.[xyzw]+)?", frag)
        if sorted(reads) != ["", ".x", ".y"]:
            raise ValueError(f"unexpected uses of {name}")
        src = once(src, f"out vec4 {name};", f"out vec2 {name};")
        frag = once(frag, f"in vec4 {name};", f"in vec2 {name};")
        src = once(src, f"{name} = o[{i}];", f"{name} = o[{i}].xy;")
    return src, frag


def fold(src, constants):
    prefix = "draws[gl_InstanceID]." if "draws[gl_InstanceID]" in src else ""
    for reg, data in constants.items():
        if data is not None:
            words = ", ".join(f"0x{v:08x}u" for v in struct.unpack("<4I", data))
            src = src.replace(f"{prefix}c[{reg}]", f"uintBitsToFloat(uvec4({words}))")
    return src


extra = fight or sys.argv[1:] == ["extra"]
if sys.argv[1:] and not extra:
    raise SystemExit("usage: vertex.py [extra|fight]")
with (out / ("constants.txt" if extra else "guards.txt")).open("w") as log:
    for program, mask, value, constants in guards():
        if extra:
            for reg, data in constants.items():
                if data is not None:
                    print(program, reg, *struct.unpack("<4I", data), file=log)
        else:
            print(program, mask, value, file=log)
        for tag in ("", ".inst"):
            vert, frag = [(root / f"{program}.{stage}{tag}.gl").read_text()
                          for stage in ("vert", "frag")]
            vert = branch(vert, mask, value)
            for mode in ("branch", "vary", "address", "math", "uv", "fold", "both"):
                if mode == "vary":
                    vert, frag = vary(vert, frag)
                elif mode == "address":
                    vert = address(vert)
                if fight and mode != "both":
                    continue
                if extra != (mode in ("uv", "fold", "both")):
                    continue
                v, f = vert, frag
                if mode == "math":
                    v = math(v)
                if mode in ("uv", "both"):
                    v, f = narrow(v, f)
                if mode in ("fold", "both"):
                    v = fold(v, constants)
                for stage, src in (("vert", v), ("frag", f)):
                    compile_stage(src, stage, out / f"{program}.{mode}.{stage}{tag}.spv")
if fight:
    with (out / "guards.txt").open("w") as log:
        for program, mask, value, _ in guards():
            print(program, mask, value, file=log)
print(len(compiled), "distinct modules")
