#!/usr/bin/env python3
"""Build standalone deko3d shader modules from the SSX3NX Vulkan sources.

Run with devkitPro's uam on PATH. For a deko3d
consumer use upper-left origin, zero-to-one depth and base vertex zero for
packed VSH draws. UBO 1 holds the original push bytes (including offsets),
UBO 4 the combiner or scene block, SSBO 5 the vertex upload buffer. Samplers
retain their original binding numbers. The Xbox fragment variants use the
general combiner interpreter unless a specialization key is supplied.
To compile a real draw, enable SSX3NX_LOG_COMBINERS=1, save a single
[COMBINER] log line to a file and pass it with --key and a separate --out.
"""

import argparse
from pathlib import Path
import re
import subprocess

SHADERS = Path(__file__).resolve().parents[1] / "src/vk/shaders"
VARIANTS = {
    "xbox.vert": [()],
    "xbox_vsh.vert": [()],
    "xbox.frag": [(), ("W_DEPTH",), ("TAGS",), ("W_DEPTH", "TAGS")],
    "crt.vert": [()],
    "crt.frag": [()],
    "present.frag": [(), ("GRAPHICS_MENU",)],
    "post.frag": [("OCCLUSION",), ("COMPOSITE",), ("SMAA", "EDGES"),
                  ("SMAA", "WEIGHTS"), ("SMAA", "BLEND"), ("SHARPEN",), ("MOTION",), ("MOTION", "LOW"),
                  ("UPSCALE",), ("EASU",)],
    "scene.frag": [(), ("MS_DEPTH",)],
    "speedlines.frag": [()],
}


def convert(name, defines, key):
    if name == "post.frag":
        root = SHADERS.parents[1] / "deko"
        source = (root / name).read_text()
        for lib in ("smaa/SMAA.hlsl", "fsr/ffx_a.h", "fsr/ffx_fsr1.h"):
            line = f'#include "{Path(lib).name}"'
            active = "SMAA" in defines if lib.startswith("smaa") else "EASU" in defines
            source = source.replace(line, (root / lib).read_text() if active else "")
    else:
        source = (SHADERS / name).read_text()
    source = source.replace("#extension GL_GOOGLE_include_directive : require", "")
    if '#include "scene_common.glsl"' in source:
        source = source.replace('#include "scene_common.glsl"',
                                (SHADERS / "scene_common.glsl").read_text())
    header = "#version 460\n" + "".join(f"#define {d} 1\n" for d in defines)
    if name == "xbox_vsh.vert":
        header += "#define SSX3_VERTEX_COLUMNS 1\n"
    if not key[0]:
        header += "#define DYNAMIC_COMBINERS 1\n"
        if name == "xbox.frag":
            header += "#define RIDER_MASK 1\n#define SOFT_SPRITE 1\n"
    source = source.replace("#version 450", header)
    source = source.replace("layout(push_constant)", "layout(std140, binding = 1)")
    source = source.replace("set = 0, ", "").replace("gl_VertexIndex", "gl_VertexID")
    if name == "xbox.frag":
        # UAM 1.1 leaves the 38-way switch in specialized draws. Constant
        # array indexing folds after inlining the unrolled combiner stages.
        if key[0]:
            a = source.index("        for (int i = 0; i < 16; i++)")
            b = source.index("        R[3] = vec4(rc.fog", a)
            source = source[:a] + "".join(f"        R[{i}] = vec4(0.0);\n" for i in range(16)) + source[b:]
            words = ", ".join(f"S{i}" for i in range(38))
            lookup = ("uint SW(uint i) { const uint words[38] = uint[38]("
                      + words + "); return words[i]; }\n")
            source = source[:source.index("uint SW(")] + lookup + source[source.index("uint U("):]
        pattern = r"layout\(constant_id = (\d+)\) const uint (\w+) = 0u;"
        source, n = re.subn(pattern, lambda m:
                            f"const uint {m[2]} = 0x{key[int(m[1])]:08x}u;", source)
        if n != len(key):
            raise ValueError("Check xbox.frag against VKR_SPEC_WORDS in vkr.c")
    return source


def compact_constants(words):
    """Map sparse direct constant operands to dense slots in the shader only."""
    operands = {}
    for pos in range(0, len(words), 8):
        # Match the reads in xbox_vsh.vert and vsh_constant_range.
        mac, ilu = words[pos] & 15, (words[pos] >> 4) & 7
        reads = (mac != 0, mac == 2 or 4 <= mac <= 12, ilu or mac in (3, 4))
        for i, read in enumerate(reads, pos + 2):
            src = words[i]
            if not read or (src & 3) in (1, 2):
                continue
            if src & (1 << 11):  # a0 can address any constant at runtime.
                return words, ()
            ci = (src >> 20) & 255
            operands[i] = ci if ci < 192 else 0
    slots = sorted(set(operands.values()))
    # Prefer the contiguous copy unless gathering saves at least half the data.
    if not slots or slots[-1] - slots[0] + 1 < 2 * len(slots):
        return words, ()
    dense = {ci: i for i, ci in enumerate(slots)}
    packed = list(words)
    for i, ci in operands.items():
        packed[i] = (words[i] & ~(255 << 20)) | (dense[ci] << 20)
    return tuple(packed), tuple(slots)


def vertex_program(words):
    """Expand the existing interpreter with constant operands for uam."""
    src = convert("xbox_vsh.vert", (), [0]*39)
    # uam implements a switch as a loop, even after constant folding.
    src = src.replace("    switch (op) {\n", "")
    src = re.sub(r"    case (\d+u): +", r"    if (op == \1) ", src)
    src = src.replace("    }\n    return a;\n}", "    return a;\n}")
    src = src.replace("    }\n    return c;\n}", "    return c;\n}")
    src = src.replace("0.001)); return a;", "0.001));")
    a = src.index("    for (int i = 0; i < 13; i++)")
    b = src.index("    O[3].w", a)
    src = src[:a] + "".join(f"    R[{i}] = O[{i}] = vec4(0.0);\n" for i in range(13)) + src[b:]
    start = src.index("    for (uint s = 0u; s < 136u; s++)")
    body = src[src.index("        uint ctl =", start):src.index("        if (((ctl >> 26)", start)]
    end = src.index("    vec4 pos = R[12]", start)
    steps = []
    for pos in range(0, len(words), 8):
        ins = words[pos:pos+8]
        args = ", ".join(f"0x{word:08x}u" for word in ins[:4])
        steps.append("    {\n"
                     f"        const uvec4 i0 = uvec4({args});\n"
                     f"        const uvec4 i1 = uvec4(0x{ins[4]:08x}u);\n"
                     + body + "    }\n")
    return src[:start] + "".join(steps) + src[end:]


def profiles(path):
    if not path:
        return
    seen = set()
    for line in path.read_text(errors="replace").splitlines():
        if not line.startswith(("[VS] ", "[FS] ", "[FW] ")):
            continue
        label, tag, *values = line.split()
        if not all(re.fullmatch("[0-9a-fA-F]{8}", word) for word in [tag] + values):
            raise ValueError(f"Invalid record for {label} {tag}")
        words = tuple(int(word, 16) for word in values)
        if (label, words) in seen:
            continue
        seen.add((label, words))
        if label == "[VS]":
            if not (8 <= len(words) <= 136*8 and len(words) % 8 == 0 and words[-8] & (1 << 26)):
                raise ValueError(f"Incomplete vertex program {tag}")
            # Lookup still matches the unmodified NV2A key byte for byte.
            packed, slots = compact_constants(words)
            yield 0, int(tag, 16), words, vertex_program(packed), slots
        else:
            if len(words) != 39 or words[0] != 1:
                raise ValueError(f"Incomplete combiner {tag}")
            depth = label == "[FW]"
            # Keep the original fragment shader for normal draws. The second
            # target and the soft-particle depth sample are opt-in costs.
            variants = [(0, ()), (2, ("RIDER_MASK",)), (4, ("RIDER_MASK", "SOFT_SPRITE"))]
            # A conditional 2D clip emits KILL even on opaque geometry.
            # The translucent variant also uses early, read-only depth.
            if not depth:
                variants.extend(((6, ("NO_CLIP2D",)), (8, ("NO_CLIP2D", "RIDER_MASK")),
                                 (10, ("NO_CLIP2D", "TRANSLUCENT")),
                                 (12, ("NO_CLIP2D", "SOFT_SPRITE", "READONLY_DEPTH"))))
            for offset, extra in variants:
                defines = (("W_DEPTH",) if depth else ()) + extra
                # Opaque, unclipped presets can write depth early. A draw
                # with an alpha test must still discard before depth writes.
                if offset in (6, 8) and words[38] == 0:
                    defines += ("EARLY_DEPTH",)
                source = convert("xbox.frag", defines, words)
                yield (2 if depth else 1) + offset, int(tag, 16), words, source, ()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=Path("build/deko-shaders"))
    parser.add_argument("--uam", default="uam")
    parser.add_argument("--key", type=Path, help="39 whitespace-separated hex words from spec_words()")
    parser.add_argument("--profile", type=Path, help="Private shader trace from SSX3NX_LOG_SHADERS=1")
    parser.add_argument("--embed", action="store_true", help="Write the Switch renderer header")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    arrays = []

    def compile_shader(glsl, symbol, source):
        glsl.write_text(source)
        dksh = glsl.with_name(glsl.name + ".dksh")
        subprocess.run([args.uam, "-s", glsl.suffix[1:], "-o", dksh, glsl], check=True)
        if args.embed:
            data = dksh.read_bytes()
            rows = [", ".join(map(str, data[i:i+32])) for i in range(0, len(data), 32)]
            arrays.append(f"static const unsigned char {symbol}[] __attribute__((aligned(256))) = {{\n"
                          + ",\n".join(rows) + "\n};\n")
        print(f"{dksh}  {dksh.stat().st_size} bytes", flush=True)

    key = [0] * 39
    if args.key:
        if args.embed:
            parser.error("--embed requires the generic fallback")
        key = [int(word, 16) for word in args.key.read_text().split("[COMBINER]")[-1].split()]
        if len(key) != 39 or any(not 0 <= word <= 0xffffffff for word in key):
            parser.error("Expected 39 unsigned 32-bit words")
    for name, variants in VARIANTS.items():
        for defines in variants:
            path = Path(name)
            suffix = "".join("_" + d.lower() for d in defines)
            symbol = path.stem + suffix + "_" + path.suffix[1:]
            if (args.embed and name not in ("post.frag", "present.frag") and
                    symbol not in {"xbox_vert", "xbox_vsh_vert", "xbox_frag", "xbox_w_depth_frag", "crt_vert"}):
                continue
            glsl = args.out / (path.stem + suffix + path.suffix)
            compile_shader(glsl, symbol, convert(name, defines, key))
    entries = []
    for kind, tag, words, source, slots in sorted(profiles(args.profile), key=lambda x: x[1]):
        name = f"preset_{len(entries)}"
        compile_shader(args.out / (name + (".frag" if kind else ".vert")), name, source)
        literals = ", ".join(f"0x{w:08x}u" for w in words)
        arrays.append(f"static const uint32_t {name}_key[] = {{{literals}}};\n")
        mapping = "NULL"
        if slots:
            mapping = name + "_slots"
            arrays.append(f"static const uint8_t {mapping}[] = {{{', '.join(map(str, slots))}}};\n")
        entries.append(f"    {{0x{tag:08x}u, {kind}, {len(words)}, {name}_key, {name}, sizeof {name}, "
                       f"{mapping}, {len(slots)}}},\n")
    if args.embed:
        arrays.append(f"enum {{ PRESET_COUNT = {len(entries)} }};\n")
        arrays.append("static const Preset presets[PRESET_COUNT+1] = {\n" + "".join(entries) + "    {0}\n};\n")
        (args.out / "shaders.h").write_text("".join(arrays))


if __name__ == "__main__":
    main()
