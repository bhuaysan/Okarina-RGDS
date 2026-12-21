"""Pack the replay's generated GLSL into the same std140 layout for both APIs."""
from pathlib import Path
import re
import subprocess
import sys

raw = Path("build/vk") / (sys.argv[1] if len(sys.argv)>1 else "raw")
block = """
layout(std140, binding=3) uniform DrawData {
    vec4 c[96], pica_const[6], pica_fog_lut[64], pica_fog_colour;
    float pica_bias[3];
    vec2 pica_depth, pad0, pica_squash, pad1;
    int pica_b, pad2, pad3, pad4;
    float pica_alpha_ref;
};
"""
for path in sorted([*raw.glob("*.vert"), *raw.glob("*.frag")]):
    src = path.read_text()
    if not src.startswith("#version 310 es"):
        raise ValueError(path)
    src = src.split("\n", 1)[1]
    src = re.sub(r"^uniform (?:vec[24]|int|float) (?:c|pica_(?:b|depth|squash|const|fog_lut|fog_colour|bias|alpha_ref|tag_value))(?:\[\d+\])?;\n", "", src, flags=re.M)
    src = re.sub(r"^.*\bpica_tag\b.*$", "", src, flags=re.M)
    src = re.sub(r"uniform sampler2D pica_sampler(\d);", r"layout(binding=\1) uniform sampler2D pica_sampler\1;", src)
    src = re.sub(r"((?:in|out) vec4 pica_o(\d);)", r"layout(location=\2) \1", src)
    for instanced in ([False, True] if raw.name == "sequence" else [False]):
        body = src
        header = "precision highp float;\nprecision highp int;\n"
        if instanced:
            # One record has the original Block stride, including tail padding.
            header += block.replace("layout(std140, binding=3) uniform DrawData",
                                    "struct Draw").replace("};", "    vec4 unused[18];\n};")
            header += "layout(std140, binding=3) uniform Batch { Draw draws[16]; };\n"
            vertex = path.suffix == ".vert"
            header += "layout(location=7) flat " + ("out" if vertex else "in") + " int drawID;\n"
            index = "gl_InstanceID" if vertex else "drawID"
            body = re.sub(r"\b(c|pica_(?:b|depth|squash|const|fog_lut|fog_colour|bias|alpha_ref))\b",
                          rf"draws[{index}].\1", body)
            if vertex:
                body, count = re.subn(r"void main\(\)\s*\{", "void main(){ drawID = gl_InstanceID;", body)
                assert count == 1
        else:
            header += block
        body = header + body
        name = str(path) + (".inst" if instanced else "")
        Path(name + ".gl").write_text("#version 310 es\n" + body)
        if sys.argv[1:] == ["fight/sequence"]:
            continue  # vertex.py compiles the guarded modules from this GLSL.
        if path.suffix == ".vert":
            body = body.replace("gl_InstanceID", "gl_InstanceIndex")
            body = body.replace("void main()", "void guest_main()")
            body += "\nvoid main(){ guest_main(); gl_Position.z = 0.5*(gl_Position.z+gl_Position.w); }\n"
        target = raw / ("vk" + path.suffix)
        target.write_text("#version 450\n" + body)
        subprocess.run(["glslangValidator", "--quiet", "-V", str(target), "-o", name + ".spv"], check=True)
        target.unlink()
